// The process check: /proc and sock_diag parsers, a snapshot of a fixture tree, the rates between two snapshots,
// every rule on made-up samples, and the package lookup with a fake package manager.

#include <arpa/inet.h>
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sock_diag.h>
#include <linux/tcp.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "features/processes/packages.hpp"
#include "features/processes/rules.hpp"
#include "features/processes/sample.hpp"
#include "platform/process_files.hpp"
#include "platform/sock_diag.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace processes = house::processes;
namespace platform = house::platform;
using house::Expected;

namespace {

[[nodiscard]] bool make_folders(const std::string& path) {
    bool ok{true};
    for (std::size_t slash{path.find('/', 1U)}; ok && (slash != std::string::npos);
         slash = path.find('/', slash + 1U)) {
        const std::string part{path.substr(0U, slash)};
        ok = (::mkdir(part.c_str(), 0700) == 0) || (errno == EEXIST);
    }
    return ok && ((::mkdir(path.c_str(), 0700) == 0) || (errno == EEXIST));
}

[[nodiscard]] bool put(const test::TempDirectory& root, const std::string& relative, const std::string& text) {
    const std::string path{root.path() + relative};
    if (!make_folders(path.substr(0U, path.rfind('/')))) {
        return false;
    }
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    if (ok) {
        ok = (std::fwrite(text.data(), 1U, text.size(), stream) == text.size());
        ok = (std::fclose(stream) == 0) && ok;
    }
    return ok;
}

[[nodiscard]] bool link(const test::TempDirectory& root, const std::string& relative, const std::string& target) {
    const std::string path{root.path() + relative};
    return make_folders(path.substr(0U, path.rfind('/'))) && (::symlink(target.c_str(), path.c_str()) == 0);
}

/// /proc/<pid>/stat with the fields the sample reads.
[[nodiscard]] std::string stat_line(const std::int32_t pid, const std::string& comm, const char state,
                                    const std::int32_t ppid, const std::uint64_t cpu, const std::uint32_t threads) {
    return std::to_string(pid) + " (" + comm + ") " + state + " " + std::to_string(ppid) + " " + std::to_string(pid) +
           " " + std::to_string(pid) + " 0 -1 0 0 0 0 0 " + std::to_string(cpu) + " 0 0 0 20 0 " +
           std::to_string(threads) + " 0 5000 1000000 100 0 0 0\n";
}

[[nodiscard]] std::string status_text(const std::string& name, const std::uint32_t uid, const std::uint64_t rss_kb) {
    return "Name:\t" + name + "\nUid:\t" + std::to_string(uid) + "\t" + std::to_string(uid) + "\t" +
           std::to_string(uid) + "\t" + std::to_string(uid) + "\nVmRSS:\t" + std::to_string(rss_kb) +
           " kB\nThreads:\t3\nTracerPid:\t0\n";
}

constexpr const char* kMeminfo{"MemTotal: 8000000 kB\nMemFree: 1000000 kB\nMemAvailable: 4000000 kB\n"};

/// A machine of one process (pid 100) with its details, a kernel thread (pid 3) and kthreadd (pid 2).
[[nodiscard]] bool make_machine(const test::TempDirectory& root) {
    const std::string cgroup{"/sys/fs/cgroup/user.slice/app.scope"};
    return put(root, "/proc/stat",
               "cpu  100 0 50 800 50 0 0 0 0 0\ncpu0 50 0 25 400 25 0 0 0\ncpu1 50 0 25 400 25 0 0 0\n"
               "intr 1\n") &&
           put(root, "/proc/meminfo", kMeminfo) &&
           put(root, "/proc/2/stat", stat_line(2, "kthreadd", 'S', 0, 0U, 1U)) &&
           put(root, "/proc/2/status", status_text("kthreadd", 0U, 0U)) &&
           put(root, "/proc/3/stat", stat_line(3, "kworker/0:1", 'I', 2, 0U, 1U)) &&
           put(root, "/proc/3/status", status_text("kworker/0:1", 0U, 0U)) &&
           put(root, "/proc/100/stat", stat_line(100, "evil", 'S', 1, 40U, 3U)) &&
           put(root, "/proc/100/status", status_text("evil", 1000U, 2048U)) &&
           put(root, "/proc/100/io", "rchar: 1\nwchar: 2\nread_bytes: 4096\nwrite_bytes: 8192\n") &&
           put(root, "/proc/100/limits",
               "Limit                     Soft Limit           Hard Limit           Units\n"
               "Max open files            1024                 524288               files\n") &&
           put(root, "/proc/100/cmdline", std::string{"/tmp/evil\0--quiet\0", 18U}) &&
           put(root, "/proc/100/environ", std::string{"PATH=/bin\0LD_PRELOAD=/tmp/hook.so\0", 34U}) &&
           put(root, "/proc/100/cgroup", "0::/user.slice/app.scope\n") &&
           link(root, "/proc/100/exe", "/tmp/evil (deleted)") && link(root, "/proc/100/fd/0", "/dev/null") &&
           link(root, "/proc/100/fd/3", "socket:[555]") && link(root, "/proc/100/fd/4", "socket:[556]") &&
           put(root, cgroup + "/pids.current", "30\n") && put(root, cgroup + "/pids.max", "32\n") &&
           put(root, cgroup + "/memory.current", "1000\n") && put(root, cgroup + "/memory.max", "max\n") &&
           put(root, cgroup + "/cgroup.freeze", "0\n");
}

[[nodiscard]] processes::SocketReader fake_sockets(const std::uint64_t bytes) {
    return [bytes]() {
        std::vector<platform::TcpSocket> sockets(2U);
        sockets[0].inode = 556U;
        sockets[0].listening = true;
        sockets[0].local_port = 4444U;
        sockets[1].inode = 555U;
        sockets[1].has_bytes = true;
        sockets[1].bytes_acked = bytes;
        sockets[1].bytes_received = bytes;
        return Expected<std::vector<platform::TcpSocket>>::success(std::move(sockets));
    };
}

/// A made-up process for the rules, there for the whole sample.
[[nodiscard]] processes::ProcessSample made(const std::int32_t pid, const std::string& comm) {
    processes::ProcessSample process{};
    process.facts.pid = pid;
    process.facts.ppid = 500;
    process.facts.uid = 1000U;
    process.facts.comm = comm;
    process.facts.state = 'S';
    process.facts.threads = 1U;
    process.facts.tty_nr = 34816;
    process.whole_sample = true;
    return process;
}

[[nodiscard]] bool has(const std::vector<processes::Finding>& findings, const processes::FindingKind kind,
                       const std::int32_t pid) {
    return std::any_of(findings.begin(), findings.end(), [kind, pid](const processes::Finding& finding) {
        return (finding.kind == kind) &&
               (std::find(finding.pids.begin(), finding.pids.end(), pid) != finding.pids.end());
    });
}

/// Appends one netlink message of @p type with @p payload to @p datagram, aligned as the kernel does.
void append_message(std::vector<std::uint8_t>& datagram, const std::uint16_t type,
                    const std::vector<std::uint8_t>& payload) {
    nlmsghdr header{};
    header.nlmsg_len = static_cast<std::uint32_t>(NLMSG_HDRLEN + payload.size());
    header.nlmsg_type = type;
    const std::size_t start{datagram.size()};
    datagram.resize(start + NLMSG_ALIGN(header.nlmsg_len));
    std::memcpy(datagram.data() + start, &header, sizeof(header));
    std::memcpy(datagram.data() + start + NLMSG_HDRLEN, payload.data(), payload.size());
}

}  // namespace

TEST_CASE(proc_files_parse_cpu_times_limits_and_socket_links) {
    const Expected<platform::CpuTimes> times{
        platform::parse_cpu_times("cpu  1 2 3 4 5 6 7 8 9 10\ncpu0 1 1 1 1\ncpu1 1 1 1 1\ncpufreq 3\n")};
    REQUIRE(times.has_value());
    CHECK(times.value().total == 36U);  // guest and guest_nice are already in user and nice
    CHECK(times.value().idle == 9U);
    CHECK(times.value().cores == 2U);
    CHECK(!platform::parse_cpu_times("intr 1\n").has_value());

    CHECK(platform::parse_open_files_limit("Max open files  1024  4096  files\n").value_or(0U) == 1024U);
    CHECK(platform::parse_open_files_limit("Max open files  unlimited  unlimited  files\n").value_or(0U) == UINT64_MAX);
    CHECK(platform::parse_open_files_limit("Max processes 10 10\n").status() == takt::Status::kNotFound);

    CHECK(platform::parse_socket_link("socket:[12345]").value_or(0U) == 12345U);
    CHECK(!platform::parse_socket_link("pipe:[12]").has_value());
    CHECK(!platform::parse_socket_link("socket:[]").has_value());
}

TEST_CASE(sock_diag_parses_sockets_their_bytes_and_errors) {
    inet_diag_msg message{};
    message.idiag_state = 1U;
    message.idiag_uid = 1000U;
    message.idiag_inode = 777U;
    message.id.idiag_sport = htons(443U);
    tcp_info info{};
    info.tcpi_bytes_acked = 10U;
    info.tcpi_bytes_received = 20U;
    std::vector<std::uint8_t> payload(NLMSG_ALIGN(sizeof(message)) + RTA_LENGTH(sizeof(info)));
    std::memcpy(payload.data(), &message, sizeof(message));
    rtattr attribute{};
    attribute.rta_len = static_cast<std::uint16_t>(RTA_LENGTH(sizeof(info)));
    attribute.rta_type = INET_DIAG_INFO;
    std::memcpy(payload.data() + NLMSG_ALIGN(sizeof(message)), &attribute, sizeof(attribute));
    std::memcpy(payload.data() + NLMSG_ALIGN(sizeof(message)) + RTA_LENGTH(0U), &info, sizeof(info));

    std::vector<std::uint8_t> datagram{};
    append_message(datagram, SOCK_DIAG_BY_FAMILY, payload);
    append_message(datagram, NLMSG_DONE, std::vector<std::uint8_t>(4U));
    std::vector<platform::TcpSocket> sockets{};
    bool done{false};
    CHECK(platform::parse_sock_diag(takt::Span<const std::uint8_t>{datagram.data(), datagram.size()}, sockets, done) ==
          takt::Status::kOk);
    CHECK(done);
    REQUIRE(sockets.size() == 1U);
    CHECK(sockets[0].inode == 777U);
    CHECK(sockets[0].local_port == 443U);
    CHECK(!sockets[0].listening);
    CHECK(sockets[0].has_bytes);
    CHECK(sockets[0].bytes_received == 20U);

    std::vector<std::uint8_t> refused{};
    const int error{-EPERM};
    std::vector<std::uint8_t> error_payload(sizeof(nlmsgerr));
    std::memcpy(error_payload.data(), &error, sizeof(error));
    append_message(refused, NLMSG_ERROR, error_payload);
    done = false;
    CHECK(platform::parse_sock_diag(takt::Span<const std::uint8_t>{refused.data(), refused.size()}, sockets, done) ==
          takt::Status::kPermissionDenied);

    std::vector<std::uint8_t> broken(datagram.begin(), datagram.begin() + 20);
    CHECK(platform::parse_sock_diag(takt::Span<const std::uint8_t>{broken.data(), broken.size()}, sockets, done) ==
          takt::Status::kInvalidArgument);
}

TEST_CASE(live_tcp_table_and_own_descriptors_are_readable) {
    const Expected<std::vector<platform::TcpSocket>> sockets{platform::read_tcp_sockets()};
    CHECK((sockets.has_value() || (sockets.status() == takt::Status::kNotSupported) ||
           (sockets.status() == takt::Status::kPermissionDenied)));
    const Expected<std::vector<std::uint64_t>> inodes{
        platform::read_socket_inodes(platform::SystemRoots{}, ::getpid(), 4096U)};
    CHECK(inodes.has_value());
    CHECK(platform::read_open_files_limit(platform::SystemRoots{}, ::getpid()).has_value());
    CHECK(platform::read_cpu_times(platform::SystemRoots{}).has_value());
}

TEST_CASE(snapshot_reads_a_fixture_machine) {
    const test::TempDirectory folder{};
    REQUIRE(make_machine(folder));
    processes::SnapshotOptions options{};
    options.sockets = fake_sockets(100U);
    const processes::Snapshot snapshot{processes::take_snapshot(platform::SystemRoots{folder.path()}, options)};
    CHECK(snapshot.has_cpu);
    CHECK(snapshot.cpu.cores == 2U);
    CHECK(snapshot.has_memory);
    CHECK(snapshot.has_sockets);
    REQUIRE(snapshot.processes.size() == 3U);
    CHECK(snapshot.processes[1].kernel_thread);  // pid 3, a child of kthreadd
    const processes::ProcessFacts& evil{snapshot.processes[2]};
    CHECK(evil.pid == 100);
    CHECK(evil.uid == 1000U);
    CHECK(evil.rss == std::uint64_t{2048U} * 1024U);
    CHECK(evil.has_exe);
    CHECK(evil.exe.deleted);
    CHECK(evil.exe.path == "/tmp/evil");
    CHECK(evil.has_fds);
    CHECK(evil.fds == 3U);
    CHECK(evil.fd_limit == 1024U);
    CHECK(evil.ld_preload);
    CHECK(evil.sockets == (std::vector<std::uint64_t>{555U, 556U}));
    CHECK(evil.cgroup == "/user.slice/app.scope");
    CHECK(evil.cgroup_pids == 30U);
    CHECK(evil.cgroup_pids_max == 32U);
    CHECK(evil.cgroup_memory_max == UINT64_MAX);
    CHECK(evil.has_io);
    CHECK(evil.io.write_bytes == 8192U);
}

TEST_CASE(combine_gives_rates_over_the_sample) {
    const test::TempDirectory folder{};
    REQUIRE(make_machine(folder));
    processes::SnapshotOptions options{};
    options.sockets = fake_sockets(100U);
    processes::Snapshot first{processes::take_snapshot(platform::SystemRoots{folder.path()}, options)};
    options.sockets = fake_sockets(1100U);
    processes::Snapshot second{processes::take_snapshot(platform::SystemRoots{folder.path()}, options)};
    // Two seconds later, on two cores at 100 ticks a second: 400 machine ticks, 300 of them this process's.
    first.taken_ns = 0;
    second.taken_ns = 2000000000;
    second.cpu.total = first.cpu.total + 400U;
    second.processes[2].cpu_ticks = first.processes[2].cpu_ticks + 300U;
    second.processes[2].io.read_bytes = first.processes[2].io.read_bytes + 2000U;
    first.processes[2].state = 'D';
    second.processes[2].state = 'D';
    const processes::Sample sample{processes::combine(first, second, 100U)};
    REQUIRE(sample.processes.size() == 3U);
    const processes::ProcessSample& evil{sample.processes[2]};
    CHECK(evil.whole_sample);
    CHECK((evil.cpu_machine > 0.74) && (evil.cpu_machine < 0.76));
    CHECK((evil.cpu_core > 1.49) && (evil.cpu_core < 1.51));
    CHECK(evil.read_per_second == 1000U);
    CHECK(evil.stuck);
    CHECK(evil.connections == 1U);
    CHECK(evil.network_per_second == 1000U);  // (2200 - 200) bytes in 2 s
    CHECK(evil.listening_ports == (std::vector<std::uint16_t>{4444U}));

    // A process that started again under the same pid is not the same process.
    second.processes[2].start_ticks += 1U;
    const processes::Sample restarted{processes::combine(first, second, 100U)};
    CHECK(!restarted.processes[2].whole_sample);
    CHECK(restarted.processes[2].cpu_machine < 0.001);
}

TEST_CASE(rules_find_heavy_use_and_stuck_states) {
    processes::Sample sample{};
    sample.cores = 4U;
    sample.has_memory = true;
    sample.memory.total = std::uint64_t{4} * 1024U * 1024U * 1024U;
    sample.processes.push_back(made(10, "busy"));
    sample.processes.back().cpu_machine = 0.6;
    sample.processes.back().cpu_core = 2.4;
    sample.processes.push_back(made(11, "spinner"));
    sample.processes.back().cpu_core = 0.95;
    sample.processes.back().cpu_machine = 0.24;
    sample.processes.push_back(made(12, "hog"));
    sample.processes.back().facts.rss = std::uint64_t{2} * 1024U * 1024U * 1024U;
    sample.processes.push_back(made(13, "leaky"));
    sample.processes.back().facts.has_fds = true;
    sample.processes.back().facts.fds = 900U;
    sample.processes.back().facts.has_fd_limit = true;
    sample.processes.back().facts.fd_limit = 1024U;
    sample.processes.push_back(made(14, "threads"));
    sample.processes.back().facts.threads = 2000U;
    sample.processes.push_back(made(15, "paused"));
    sample.processes.back().facts.state = 'T';
    sample.processes.push_back(made(16, "nfs"));
    sample.processes.back().stuck = true;
    sample.processes.push_back(made(17, "copier"));
    sample.processes.back().read_per_second = std::uint64_t{60U} * 1024U * 1024U;
    sample.processes.push_back(made(18, "server"));
    sample.processes.back().connections = 600U;
    sample.processes.back().network_per_second = std::uint64_t{20U} * 1024U * 1024U;
    sample.processes.push_back(made(19, "self"));
    sample.processes.back().cpu_machine = 0.9;
    processes::RuleContext context{};
    context.uid = 1000U;
    context.self_pid = 19;
    const std::vector<processes::Finding> findings{processes::check(sample, context, processes::Thresholds{})};
    CHECK(has(findings, processes::FindingKind::kHighCpu, 10));
    CHECK(has(findings, processes::FindingKind::kHighCpu, 11));
    CHECK(has(findings, processes::FindingKind::kHighMemory, 12));
    CHECK(has(findings, processes::FindingKind::kManyDescriptors, 13));
    CHECK(has(findings, processes::FindingKind::kManyThreads, 14));
    CHECK(has(findings, processes::FindingKind::kStopped, 15));
    CHECK(has(findings, processes::FindingKind::kStuck, 16));
    CHECK(has(findings, processes::FindingKind::kHighDiskIo, 17));
    CHECK(has(findings, processes::FindingKind::kManyConnections, 18));
    CHECK(has(findings, processes::FindingKind::kHighNetwork, 18));
    CHECK(!has(findings, processes::FindingKind::kHighCpu, 19));  // the check itself
    // Most severe first: warnings before notes.
    REQUIRE(!findings.empty());
    CHECK(findings.front().severity == processes::Severity::kWarning);
    CHECK(findings.back().severity == processes::Severity::kNote);
}

TEST_CASE(rules_find_programs_that_hide) {
    processes::Sample sample{};
    sample.processes.push_back(made(20, "kworker"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/home/ann/.cache/k";
    sample.processes.back().facts.cmdline = {"[kworker/0:2]"};
    sample.processes.push_back(made(21, "sshd"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/var/lib/x/sshd";
    sample.processes.push_back(made(22, "systemd-logind"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/usr/lib/systemd/systemd-logind";
    sample.processes.push_back(made(23, "crom"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/home/ann/crom";
    sample.processes.push_back(made(24, "invoice.pdf"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/home/ann/Downloads/invoice.PDF";
    sample.processes.push_back(made(25, "binned"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/home/ann/.local/share/Trash/files/binned";
    sample.processes.push_back(made(26, "dropper"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/dev/shm/dropper";
    sample.processes.push_back(made(27, "hidden"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/home/ann/.config/hidden/run";
    sample.processes.push_back(made(28, "rustc"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/home/ann/.cargo/bin/rustc";
    sample.processes.push_back(made(29, "memfd"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe = {"/memfd:x", true};
    sample.processes.push_back(made(30, "firefox"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe = {"/usr/lib/firefox/firefox", true};
    sample.processes.push_back(made(31, "devserver"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/home/ann/project/devserver";
    sample.processes.back().listening_ports = {8080U};
    sample.processes.push_back(made(32, "hooked"));
    sample.processes.back().facts.has_environ = true;
    sample.processes.back().facts.ld_preload = true;
    sample.processes.back().facts.tracer_pid = 31;
    sample.processes.push_back(made(33, "contained"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/usr/local/bin/app";
    sample.processes.back().facts.cgroup = "/system.slice/docker-abc.scope";
    sample.processes.back().listening_ports = {80U};

    // Found on a real desktop: a snap's own LD_PRELOAD, and an editor extension listening for its editor.
    sample.processes.push_back(made(34, "snapped"));
    sample.processes.back().facts.has_environ = true;
    sample.processes.back().facts.ld_preload = true;
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/snap/firmware-updater/293/bin/firmware-notifier";
    sample.processes.push_back(made(35, "claude"));
    sample.processes.back().facts.has_exe = true;
    sample.processes.back().facts.exe.path = "/home/ann/.vscode/extensions/x/claude";
    sample.processes.back().listening_ports = {38401U};

    std::vector<std::string> asked{};
    processes::RuleContext context{};
    context.uid = 1000U;
    context.owner = [&asked](const std::string& path) {
        asked.push_back(path);
        return processes::Ownership::kNotPackaged;
    };
    const std::vector<processes::Finding> findings{processes::check(sample, context, processes::Thresholds{})};
    CHECK(has(findings, processes::FindingKind::kNameImpostor, 20));
    CHECK(has(findings, processes::FindingKind::kNameImpostor, 21));
    CHECK(!has(findings, processes::FindingKind::kNameImpostor, 22));  // where systemd-logind belongs
    CHECK(has(findings, processes::FindingKind::kNameImpostor, 23));   // one letter from cron
    CHECK(has(findings, processes::FindingKind::kDisguisedName, 24));
    CHECK(has(findings, processes::FindingKind::kRunsFromDownloads, 24));
    CHECK(has(findings, processes::FindingKind::kRunsFromTrash, 25));
    CHECK(has(findings, processes::FindingKind::kNotPackaged, 26));
    CHECK(has(findings, processes::FindingKind::kNotPackaged, 27));
    CHECK(!has(findings, processes::FindingKind::kNotPackaged, 28));  // a tool's own folder
    CHECK(has(findings, processes::FindingKind::kDeletedExecutable, 29));
    CHECK(has(findings, processes::FindingKind::kDeletedExecutable, 30));
    CHECK(has(findings, processes::FindingKind::kListensNotPackaged, 31));
    CHECK(has(findings, processes::FindingKind::kLdPreload, 32));
    CHECK(has(findings, processes::FindingKind::kTraced, 32));
    CHECK(!has(findings, processes::FindingKind::kListensNotPackaged, 33));  // a container's files
    CHECK(has(findings, processes::FindingKind::kLdPreload, 34));
    CHECK(has(findings, processes::FindingKind::kListensNotPackaged, 35));
    for (const processes::Finding& finding : findings) {
        if ((finding.pids.front() == 34) || (finding.pids.front() == 35)) {
            CHECK(finding.severity == processes::Severity::kNote);  // not worth a warning on a desktop
        }
        if ((finding.kind == processes::FindingKind::kLdPreload) && (finding.pids.front() == 32)) {
            CHECK(finding.severity == processes::Severity::kWarning);
        }
        if ((finding.kind == processes::FindingKind::kListensNotPackaged) && (finding.pids.front() == 31)) {
            CHECK(finding.severity == processes::Severity::kWarning);  // a project's own server stays a warning
        }
        if ((finding.kind == processes::FindingKind::kDeletedExecutable) && (finding.pids.front() == 30)) {
            CHECK(finding.severity == processes::Severity::kNote);  // replaced by an update
        }
        if ((finding.kind == processes::FindingKind::kDeletedExecutable) && (finding.pids.front() == 29)) {
            CHECK(finding.severity == processes::Severity::kSuspicious);
        }
    }
    // The package database is asked only about the unusual places.
    CHECK(std::find(asked.begin(), asked.end(), "/dev/shm/dropper") == asked.end());
    CHECK(std::find(asked.begin(), asked.end(), "/home/ann/.config/hidden/run") != asked.end());
    CHECK(findings.front().severity == processes::Severity::kSuspicious);
}

TEST_CASE(rules_group_zombies_copies_leftovers_and_cgroup_limits) {
    processes::Sample sample{};
    sample.processes.push_back(made(1, "systemd"));
    sample.processes.push_back(made(40, "parent"));
    for (std::int32_t pid{41}; pid < 44; ++pid) {
        sample.processes.push_back(made(pid, "child"));
        sample.processes.back().facts.state = 'Z';
        sample.processes.back().facts.ppid = 40;
    }
    for (std::int32_t pid{100}; pid < 160; ++pid) {
        sample.processes.push_back(made(pid, "worker"));
        sample.processes.back().facts.has_exe = true;
        sample.processes.back().facts.exe.path = "/usr/bin/worker";
    }
    sample.processes.push_back(made(200, "node"));
    sample.processes.back().facts.ppid = 1;
    sample.processes.back().facts.tty_nr = 0;
    sample.processes.back().facts.cgroup = "/user.slice/user-1000.slice/user@1000.service/app.slice/x.scope";
    sample.processes.push_back(made(201, "python3"));
    sample.processes.back().facts.ppid = 1;
    sample.processes.back().facts.tty_nr = 0;
    sample.processes.back().facts.cgroup = "/system.slice/thing.service";  // a service, started on purpose
    sample.processes.push_back(made(202, "full"));
    sample.processes.back().facts.cgroup = "/user.slice/limited.scope";
    sample.processes.back().facts.cgroup_pids = 95U;
    sample.processes.back().facts.cgroup_pids_max = 100U;
    sample.processes.push_back(made(203, "full2"));
    sample.processes.back().facts.cgroup = "/user.slice/limited.scope";
    processes::RuleContext context{};
    context.uid = 1000U;
    const std::vector<processes::Finding> findings{processes::check(sample, context, processes::Thresholds{})};
    CHECK(has(findings, processes::FindingKind::kZombies, 41));
    CHECK(has(findings, processes::FindingKind::kZombies, 43));
    CHECK(has(findings, processes::FindingKind::kManyCopies, 100));
    CHECK(has(findings, processes::FindingKind::kLeftover, 200));
    CHECK(!has(findings, processes::FindingKind::kLeftover, 201));
    CHECK(has(findings, processes::FindingKind::kNearLimits, 202));
    CHECK(has(findings, processes::FindingKind::kNearLimits, 203));
    const auto zombies{std::count_if(findings.begin(), findings.end(), [](const processes::Finding& finding) {
        return finding.kind == processes::FindingKind::kZombies;
    })};
    CHECK(zombies == 1);
    for (const processes::Finding& finding : findings) {
        CHECK(!processes::kind_name(finding.kind).empty());
        CHECK(!finding.title.empty());
    }
}

TEST_CASE(rule_helpers) {
    CHECK(processes::one_letter_away("cron", "crom"));
    CHECK(processes::one_letter_away("sshd", "ssh"));
    CHECK(processes::one_letter_away("sshd", "sshdd"));
    CHECK(!processes::one_letter_away("sshd", "sshd"));
    CHECK(!processes::one_letter_away("cron", "bash"));
    CHECK(processes::looks_disguised("invoice.pdf"));
    CHECK(processes::looks_disguised("photo.JPG"));
    CHECK(processes::looks_disguised("run "));
    // "fdp." + U+202E (right-to-left override, as UTF-8 bytes) + "exe": the override shows the rest reversed, so a
    // program can pass for a "....pdf" document.
    std::string disguised{"fdp."};
    disguised += static_cast<char>(0xE2);
    disguised += static_cast<char>(0x80);
    disguised += static_cast<char>(0xAE);
    disguised += "exe";
    CHECK(processes::looks_disguised(disguised));
    CHECK(!processes::looks_disguised("python3"));
    CHECK(processes::is_system_path("/usr/bin/x"));
    CHECK(!processes::is_system_path("/usr"));
    CHECK(!processes::is_system_path("/home/u/bin/x"));
}

TEST_CASE(package_lookup_asks_once_and_knows_merged_usr) {
    std::vector<std::string> calls{};
    bool runs{true};
    processes::PackageLookup lookup{"/usr/bin/dpkg",
                                    [&calls, &runs](const std::vector<std::string>& arguments, bool& ran) {
                                        calls.push_back(arguments.back());
                                        ran = runs;
                                        return arguments.back() == "/bin/ls";
                                    }};
    CHECK(lookup.owner("/usr/bin/ls") == processes::Ownership::kPackaged);  // shipped as /bin/ls
    CHECK(calls == (std::vector<std::string>{"/usr/bin/ls", "/bin/ls"}));
    CHECK(lookup.owner("/usr/bin/ls") == processes::Ownership::kPackaged);
    CHECK(calls.size() == 2U);  // cached
    CHECK(lookup.owner("/home/ann/tool") == processes::Ownership::kNotPackaged);
    runs = false;
    CHECK(lookup.owner("/opt/x") == processes::Ownership::kUnknown);
    CHECK(lookup.owner("relative") == processes::Ownership::kUnknown);

    processes::PackageLookup none{std::string{}, {}};
    CHECK(none.owner("/usr/bin/ls") == processes::Ownership::kUnknown);
}
