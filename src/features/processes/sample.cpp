#include "features/processes/sample.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <string>
#include <thread>

#include "takt/time/clock.hpp"

namespace house::processes {

namespace {

constexpr std::int32_t kKernelThreadDaemon{2};  // kthreadd: the parent of every kernel thread
constexpr std::uint32_t kStepsPerSecond{10U};
constexpr std::chrono::milliseconds kStep{100};
constexpr double kNanosPerSecond{1e9};

[[nodiscard]] const ProcessFacts* find_process(const std::vector<ProcessFacts>& processes, const std::int32_t pid) {
    const auto found{
        std::lower_bound(processes.begin(), processes.end(), pid,
                         [](const ProcessFacts& facts, const std::int32_t key) noexcept { return facts.pid < key; })};
    return ((found != processes.end()) && (found->pid == pid)) ? &*found : nullptr;
}

[[nodiscard]] const platform::TcpSocket* find_socket(const std::vector<platform::TcpSocket>& sockets,
                                                     const std::uint64_t inode) {
    const auto found{std::lower_bound(
        sockets.begin(), sockets.end(), inode,
        [](const platform::TcpSocket& socket, const std::uint64_t key) noexcept { return socket.inode < key; })};
    return ((found != sockets.end()) && (found->inode == inode)) ? &*found : nullptr;
}

[[nodiscard]] std::uint64_t moved(const platform::TcpSocket& socket) noexcept {
    return socket.bytes_acked + socket.bytes_received;
}

[[nodiscard]] std::uint64_t difference(const std::uint64_t now, const std::uint64_t before) noexcept {
    return (now > before) ? (now - before) : 0U;
}

[[nodiscard]] std::uint64_t per_second(const std::uint64_t amount, const double seconds) noexcept {
    return (seconds > 0.0) ? static_cast<std::uint64_t>(static_cast<double>(amount) / seconds) : 0U;
}

/// One cgroup's facts, read once per snapshot however many processes it holds.
struct CgroupFacts final {
    bool frozen{false};
    std::uint64_t pids{0};
    std::uint64_t pids_max{0};
    std::uint64_t memory{0};
    std::uint64_t memory_max{0};
};

using CgroupCache = std::map<std::string, CgroupFacts>;

[[nodiscard]] const CgroupFacts& cgroup_facts(const platform::SystemRoots& roots, const std::string& path,
                                              CgroupCache& cache) {
    const auto known{cache.find(path)};
    if (known != cache.end()) {
        return known->second;
    }
    CgroupFacts facts{};
    facts.frozen = platform::read_cgroup_value(roots, path, "cgroup.freeze").value_or(0U) == 1U;
    facts.pids = platform::read_cgroup_value(roots, path, "pids.current").value_or(0U);
    facts.pids_max = platform::read_cgroup_value(roots, path, "pids.max").value_or(0U);
    facts.memory = platform::read_cgroup_value(roots, path, "memory.current").value_or(0U);
    facts.memory_max = platform::read_cgroup_value(roots, path, "memory.max").value_or(0U);
    return cache.emplace(path, facts).first->second;
}

void read_details(const platform::SystemRoots& roots, const SnapshotOptions& options, CgroupCache& cgroups,
                  ProcessFacts& facts) {
    const Expected<platform::ProcessExe> exe{platform::read_exe(roots, facts.pid)};
    facts.has_exe = exe.has_value();
    if (facts.has_exe) {
        facts.exe = exe.value();
    }
    const Expected<std::vector<std::string>> cmdline{platform::read_cmdline(roots, facts.pid)};
    if (cmdline.has_value()) {
        facts.cmdline = cmdline.value();
    }
    const Expected<std::string> cgroup{platform::read_cgroup_path(roots, facts.pid)};
    if (cgroup.has_value()) {
        facts.cgroup = cgroup.value();
        const CgroupFacts& limits{cgroup_facts(roots, facts.cgroup, cgroups)};
        facts.frozen = limits.frozen;
        facts.cgroup_pids = limits.pids;
        facts.cgroup_pids_max = limits.pids_max;
        facts.cgroup_memory = limits.memory;
        facts.cgroup_memory_max = limits.memory_max;
    }
    const takt::Result<std::uint64_t> fds{platform::count_open_files(roots, facts.pid, options.max_fds)};
    facts.has_fds = fds.has_value();
    facts.fds = fds.value_or(0U);
    const takt::Result<std::uint64_t> limit{platform::read_open_files_limit(roots, facts.pid)};
    facts.has_fd_limit = limit.has_value();
    facts.fd_limit = limit.value_or(0U);
    const Expected<platform::Variables> environment{platform::read_environ(roots, facts.pid)};
    facts.has_environ = environment.has_value();
    if (facts.has_environ) {
        const auto preload{environment.value().find("LD_PRELOAD")};
        facts.ld_preload = (preload != environment.value().end()) && !preload->second.empty();
    }
    const Expected<std::vector<std::uint64_t>> sockets{platform::read_socket_inodes(roots, facts.pid, options.max_fds)};
    if (sockets.has_value()) {
        facts.sockets = sockets.value();
    }
}

}  // namespace

Snapshot take_snapshot(const platform::SystemRoots& roots, const SnapshotOptions& options) {
    Snapshot snapshot{};
    snapshot.taken_ns = takt::MonotonicClock::now().time_since_epoch().count();
    const Expected<platform::CpuTimes> cpu{platform::read_cpu_times(roots)};
    snapshot.has_cpu = cpu.has_value();
    if (snapshot.has_cpu) {
        snapshot.cpu = cpu.value();
    }
    const takt::Result<platform::MemInfo> memory{platform::read_meminfo(roots)};
    snapshot.has_memory = memory.has_value();
    if (snapshot.has_memory) {
        snapshot.memory = memory.value();
    }
    Expected<std::vector<platform::TcpSocket>> sockets{options.sockets ? options.sockets()
                                                                       : platform::read_tcp_sockets()};
    snapshot.has_sockets = sockets.has_value();
    if (snapshot.has_sockets) {
        snapshot.sockets = sockets.take();
        std::sort(snapshot.sockets.begin(), snapshot.sockets.end(),
                  [](const platform::TcpSocket& left, const platform::TcpSocket& right) noexcept {
                      return left.inode < right.inode;
                  });
    }

    const Expected<std::vector<std::int32_t>> pids{platform::list_processes(roots)};
    if (!pids.has_value()) {
        return snapshot;
    }
    snapshot.processes.reserve(pids.value().size());
    CgroupCache cgroups{};
    for (const std::int32_t pid : pids.value()) {
        const Expected<platform::ProcessStat> stat{platform::read_process_stat(roots, pid)};
        const Expected<platform::ProcessStatus> status{platform::read_process_status(roots, pid)};
        // A process that ended between the listing and the reads is not there.
        if (!stat.has_value() || !status.has_value()) {
            continue;
        }
        ProcessFacts facts{};
        facts.pid = pid;
        facts.ppid = stat.value().ppid;
        facts.session = stat.value().session;
        facts.tty_nr = stat.value().tty_nr;
        facts.uid = status.value().real_uid;
        facts.comm = stat.value().comm;
        facts.state = stat.value().state;
        facts.threads = status.value().threads;
        facts.cpu_ticks = stat.value().utime_ticks + stat.value().stime_ticks;
        facts.start_ticks = stat.value().start_time_ticks;
        facts.rss = status.value().vm_rss_bytes;
        facts.swap = status.value().vm_swap_bytes;
        facts.tracer_pid = status.value().tracer_pid;
        facts.kernel_thread = (pid == kKernelThreadDaemon) || (facts.ppid == kKernelThreadDaemon);
        const takt::Result<platform::ProcessIo> io{platform::read_process_io(roots, pid)};
        facts.has_io = io.has_value();
        if (facts.has_io) {
            facts.io = io.value();
        }
        if (options.details && !facts.kernel_thread) {
            read_details(roots, options, cgroups, facts);
        }
        snapshot.processes.push_back(std::move(facts));
    }
    std::sort(snapshot.processes.begin(), snapshot.processes.end(),
              [](const ProcessFacts& left, const ProcessFacts& right) noexcept { return left.pid < right.pid; });
    return snapshot;
}

namespace {

/// Fills what needs both snapshots of the same process: CPU, disk traffic and whether it stayed in state D.
void compare_usage(const ProcessFacts& before, const std::uint64_t machine_ticks, const double core_ticks,
                   const double seconds, ProcessSample& process) noexcept {
    const ProcessFacts& facts{process.facts};
    const std::uint64_t used{difference(facts.cpu_ticks, before.cpu_ticks)};
    process.cpu_machine = (machine_ticks > 0U) ? (static_cast<double>(used) / static_cast<double>(machine_ticks)) : 0.0;
    process.cpu_core = (core_ticks > 0.0) ? (static_cast<double>(used) / core_ticks) : 0.0;
    if (facts.has_io && before.has_io) {
        process.read_per_second = per_second(difference(facts.io.read_bytes, before.io.read_bytes), seconds);
        process.write_per_second = per_second(difference(facts.io.write_bytes, before.io.write_bytes), seconds);
    }
    process.stuck = (facts.state == 'D') && (before.state == 'D');
}

/// Fills the process's TCP connections, listening ports and network traffic from its socket inodes.
void add_sockets(const Snapshot& first, const Snapshot& second, const double seconds, ProcessSample& process) {
    std::uint64_t network{0U};
    for (const std::uint64_t inode : process.facts.sockets) {
        const platform::TcpSocket* const now{find_socket(second.sockets, inode)};
        if (now == nullptr) {
            continue;  // a UDP or Unix socket: not in the TCP table
        }
        if (now->listening) {
            process.listening_ports.push_back(now->local_port);
            continue;
        }
        ++process.connections;
        const platform::TcpSocket* const then{find_socket(first.sockets, inode)};
        // A connection opened during the sample moved all its bytes in it.
        network += difference(moved(*now), (then != nullptr) ? moved(*then) : 0U);
    }
    process.network_per_second = per_second(network, seconds);
    std::sort(process.listening_ports.begin(), process.listening_ports.end());
    process.listening_ports.erase(std::unique(process.listening_ports.begin(), process.listening_ports.end()),
                                  process.listening_ports.end());
}

}  // namespace

Sample combine(const Snapshot& first, const Snapshot& second, const std::uint64_t ticks_per_second) {
    Sample sample{};
    sample.seconds = static_cast<double>(second.taken_ns - first.taken_ns) / kNanosPerSecond;
    sample.cores = second.has_cpu ? second.cpu.cores : 0U;
    sample.has_memory = second.has_memory;
    sample.memory = second.memory;
    sample.has_sockets = second.has_sockets;
    const std::uint64_t machine_ticks{(first.has_cpu && second.has_cpu) ? difference(second.cpu.total, first.cpu.total)
                                                                        : 0U};
    const double core_ticks{sample.seconds * static_cast<double>(ticks_per_second)};
    sample.processes.reserve(second.processes.size());
    for (const ProcessFacts& facts : second.processes) {
        ProcessSample process{};
        process.facts = facts;
        const ProcessFacts* const before{find_process(first.processes, facts.pid)};
        process.whole_sample = (before != nullptr) && (before->start_ticks == facts.start_ticks);
        if (process.whole_sample) {
            compare_usage(*before, machine_ticks, core_ticks, sample.seconds, process);
        }
        add_sockets(first, second, sample.seconds, process);
        sample.processes.push_back(std::move(process));
    }
    return sample;
}

Sample take_sample(const platform::SystemRoots& roots, const SnapshotOptions& options, const std::uint32_t seconds,
                   const std::atomic<bool>* const cancel) {
    SnapshotOptions light{options};
    light.details = false;
    const Snapshot first{take_snapshot(roots, light)};
    const std::uint32_t steps{seconds * kStepsPerSecond};
    for (std::uint32_t step{0U}; step < steps; ++step) {
        if ((cancel != nullptr) && cancel->load(std::memory_order_relaxed)) {
            break;
        }
        std::this_thread::sleep_for(kStep);
    }
    const Snapshot second{take_snapshot(roots, options)};
    return combine(first, second, platform::clock_ticks_per_second().value_or(100U));
}

}  // namespace house::processes
