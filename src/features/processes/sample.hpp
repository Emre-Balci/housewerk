/// @file sample.hpp
/// @brief What the process check looks at (docs/FEATURES.md, 7): two snapshots of every process, a few seconds
///        apart, and the rates between them: CPU, disk I/O, network bytes; plus what one snapshot tells (state,
///        threads, descriptors and their limit, executable, environment, sockets).
///
/// Another user's descriptors, I/O and environment are readable only as root: those facts are then absent, never
/// guessed. Snapshots are plain data, so the rules (rules.hpp) are tested on made-up samples.

#ifndef HOUSE_FEATURES_PROCESSES_SAMPLE_HPP
#define HOUSE_FEATURES_PROCESSES_SAMPLE_HPP

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "platform/proc.hpp"
#include "platform/process_files.hpp"
#include "platform/sock_diag.hpp"
#include "platform/system_roots.hpp"

namespace house::processes {

/// One process in one snapshot.
struct ProcessFacts final {
    std::int32_t pid{0};
    std::int32_t ppid{0};
    std::int32_t session{0};
    std::int32_t tty_nr{0};  ///< 0 without a controlling terminal
    std::uint32_t uid{0};    ///< the real user
    std::string comm;        ///< the kernel's name, up to 15 bytes
    char state{'?'};         ///< R, S, D, Z, T, t, I...
    std::uint32_t threads{0};
    std::uint64_t cpu_ticks{0};    ///< user and system time
    std::uint64_t start_ticks{0};  ///< since boot: with the pid, the process's identity
    std::uint64_t rss{0};
    std::uint64_t swap{0};
    std::int32_t tracer_pid{0};
    bool kernel_thread{false};
    bool has_exe{false};
    platform::ProcessExe exe;
    std::vector<std::string> cmdline;
    std::string cgroup;  ///< the cgroup v2 path; empty on cgroup v1
    bool frozen{false};  ///< its cgroup is frozen (cgroup.freeze)
    /// Its cgroup's use and limits; a limit of UINT64_MAX is "max", 0 is unknown.
    std::uint64_t cgroup_pids{0};
    std::uint64_t cgroup_pids_max{0};
    std::uint64_t cgroup_memory{0};
    std::uint64_t cgroup_memory_max{0};
    bool has_fds{false};
    std::uint64_t fds{0};
    bool has_fd_limit{false};
    std::uint64_t fd_limit{0};
    bool has_io{false};
    platform::ProcessIo io;
    bool has_environ{false};
    bool ld_preload{false};              ///< LD_PRELOAD is set in its environment
    std::vector<std::uint64_t> sockets;  ///< socket inodes among its descriptors, sorted
};

struct Snapshot final {
    std::int64_t taken_ns{0};  ///< MonotonicClock
    bool has_cpu{false};
    platform::CpuTimes cpu;
    bool has_memory{false};
    platform::MemInfo memory;
    bool has_sockets{false};  ///< sock_diag answered
    std::vector<platform::TcpSocket> sockets;
    std::vector<ProcessFacts> processes;  ///< sorted by pid
};

using SocketReader = std::function<Expected<std::vector<platform::TcpSocket>>()>;

struct SnapshotOptions final {
    std::uint64_t max_fds{1048576U};  ///< descriptors looked at per process
    bool details{true};               ///< exe, cmdline, environment, descriptors (one snapshot needs them)
    SocketReader sockets;             ///< platform::read_tcp_sockets when empty
};

[[nodiscard]] Snapshot take_snapshot(const platform::SystemRoots& roots, const SnapshotOptions& options);

/// One process over the sample.
struct ProcessSample final {
    ProcessFacts facts;        ///< as of the second snapshot
    bool whole_sample{false};  ///< it was there at the first snapshot too (same pid and start time)
    double cpu_machine{0.0};   ///< share of the whole machine's CPU, 0 to 1
    double cpu_core{0.0};      ///< in cores: 1.0 is one core busy all the time
    std::uint64_t read_per_second{0};
    std::uint64_t write_per_second{0};
    bool stuck{false};                    ///< in uninterruptible sleep (D) at both snapshots
    std::uint64_t network_per_second{0};  ///< TCP bytes sent and received, over its sockets
    std::uint32_t connections{0};         ///< TCP sockets not listening
    std::vector<std::uint16_t> listening_ports;
};

struct Sample final {
    double seconds{0.0};
    std::uint32_t cores{0};
    bool has_memory{false};
    platform::MemInfo memory;
    bool has_sockets{false};
    std::vector<ProcessSample> processes;  ///< sorted by pid
};

/// The rates between two snapshots of the same machine. @p ticks_per_second: clock_ticks_per_second().
[[nodiscard]] Sample combine(const Snapshot& first, const Snapshot& second, std::uint64_t ticks_per_second);

/// Takes a snapshot, waits @p seconds (in steps, ending early when @p cancel is set), takes another, combines.
/// The first snapshot skips the details the second one has.
[[nodiscard]] Sample take_sample(const platform::SystemRoots& roots, const SnapshotOptions& options,
                                 std::uint32_t seconds, const std::atomic<bool>* cancel);

}  // namespace house::processes

#endif  // HOUSE_FEATURES_PROCESSES_SAMPLE_HPP
