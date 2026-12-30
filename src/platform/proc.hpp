/// @file proc.hpp
/// @brief Readers of /proc, /sys/fs/cgroup and the pressure files: processes, memory and cgroup limits.
///
/// Each reader takes the SystemRoots whose files it reads, and is a thin wrapper around a parser that works on text
/// (parse_process_stat, parse_meminfo, ...), so tests feed the parsers strings and the readers a fixture tree. A
/// field that an old kernel does not print stays 0. Parsers never crash on malformed or truncated text: they return
/// kInvalidArgument. Readers map errors faithfully: kNotFound when the process or file is gone, kPermissionDenied
/// for another user's process.

#ifndef HOUSE_PLATFORM_PROC_HPP
#define HOUSE_PLATFORM_PROC_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/environment.hpp"
#include "platform/expected.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

/// The fields of /proc/<pid>/stat that Housewerk uses (proc(5)).
struct ProcessStat final {
    std::int32_t pid{0};
    std::string comm;  ///< the executable name, up to 15 bytes, may contain spaces and parentheses
    char state{'?'};   ///< R, S, D, Z, T, ...
    std::int32_t ppid{0};
    std::int32_t pgrp{0};
    std::int32_t session{0};
    std::int32_t tty_nr{0};
    std::uint64_t utime_ticks{0};
    std::uint64_t stime_ticks{0};
    std::uint32_t num_threads{0};
    std::uint64_t start_time_ticks{0};  ///< since boot, in clock_ticks_per_second()
    std::uint64_t vsize_bytes{0};
    std::uint64_t rss_pages{0};  ///< times page_size() for bytes
};

/// The fields of /proc/<pid>/status that Housewerk uses; sizes are in bytes. Absent fields stay 0.
struct ProcessStatus final {
    std::string name;
    std::uint32_t real_uid{0};
    std::uint32_t effective_uid{0};
    std::uint64_t vm_rss_bytes{0};
    std::uint64_t rss_anon_bytes{0};   ///< Linux 4.5 and newer
    std::uint64_t rss_file_bytes{0};   ///< Linux 4.5 and newer
    std::uint64_t rss_shmem_bytes{0};  ///< Linux 4.5 and newer
    std::uint64_t vm_swap_bytes{0};
    std::uint32_t threads{0};
    std::int32_t tracer_pid{0};  ///< 0 when no debugger is attached
};

/// /proc/<pid>/io: bytes the process asked to read and write, and what reached the storage layer.
struct ProcessIo final {
    std::uint64_t rchar{0};
    std::uint64_t wchar{0};
    std::uint64_t read_bytes{0};
    std::uint64_t write_bytes{0};
};

/// Where a process's executable is, from the link /proc/<pid>/exe.
struct ProcessExe final {
    std::string path;
    bool deleted{false};  ///< the file was removed or replaced while the process runs (a package upgrade)
};

/// A file mapped into a process that was removed or replaced while mapped (a package upgrade): its line of
/// /proc/<pid>/maps ends in " (deleted)".
struct DeletedMapping final {
    std::string path;        ///< without " (deleted)"
    bool executable{false};  ///< one of its mappings is executable (code: a library or a program)
};

/// /proc/meminfo in bytes.
struct MemInfo final {
    std::uint64_t total{0};
    std::uint64_t free{0};
    std::uint64_t available{0};  ///< 0 when has_available is false (kernels before 3.14)
    std::uint64_t buffers{0};
    std::uint64_t cached{0};
    std::uint64_t swap_total{0};
    std::uint64_t swap_free{0};
    std::uint64_t dirty{0};
    std::uint64_t shmem{0};
    std::uint64_t sreclaimable{0};
    std::uint64_t committed_as{0};
    std::uint64_t commit_limit{0};
    std::uint64_t zswap{0};     ///< memory the zswap pool uses (Linux 5.19 and newer)
    std::uint64_t zswapped{0};  ///< what is stored in it, before compression (Linux 5.19 and newer)
    bool has_available{false};
    bool has_zswap{false};  ///< the Zswap lines are there
};

/// One /proc/pressure/<resource> file. Averages are percentages in hundredths ("1.25" is 125); totals are
/// microseconds of stall.
struct Pressure final {
    std::uint32_t some_avg10{0};
    std::uint32_t some_avg60{0};
    std::uint32_t some_avg300{0};
    std::uint64_t some_total_us{0};
    std::uint32_t full_avg10{0};
    std::uint32_t full_avg60{0};
    std::uint32_t full_avg300{0};
    std::uint64_t full_total_us{0};
    bool has_full{false};  ///< the file has a "full" line (always for memory and io; for cpu from Linux 5.13)
};

// Parsers on text. All return kInvalidArgument for text that is empty, truncated or malformed.

[[nodiscard]] Expected<ProcessStat> parse_process_stat(std::string_view text);
[[nodiscard]] Expected<ProcessStatus> parse_process_status(std::string_view text);
[[nodiscard]] takt::Result<ProcessIo> parse_process_io(std::string_view text) noexcept;
[[nodiscard]] takt::Result<MemInfo> parse_meminfo(std::string_view text) noexcept;
[[nodiscard]] takt::Result<Pressure> parse_pressure(std::string_view text) noexcept;
/// @return the path of the "0::/path" line of /proc/<pid>/cgroup; kNotFound when there is none (cgroup v1 only).
[[nodiscard]] Expected<std::string> parse_cgroup_path(std::string_view text);
/// @return the cgroup path systemd placed the process in: the "0::/path" line (cgroup v2), else the path of the
///         "name=systemd" hierarchy (cgroup v1, as on RHEL 7 and 8); kNotFound when there is neither.
[[nodiscard]] Expected<std::string> parse_unit_cgroup_path(std::string_view text);
/// @return the deleted files of /proc/<pid>/maps, each once, in the order first seen; pseudo mappings ([heap],
///         anonymous ones) left out. At most @p max_files are kept (the rest are not reported).
[[nodiscard]] std::vector<DeletedMapping> parse_deleted_mappings(std::string_view text, std::size_t max_files);
/// Splits the NUL-terminated arguments of /proc/<pid>/cmdline (a last one without NUL is kept).
[[nodiscard]] std::vector<std::string> parse_cmdline(std::string_view text);
/// Parses the NUL-separated NAME=value entries of /proc/<pid>/environ; entries without a name are skipped.
[[nodiscard]] Variables parse_environ(std::string_view text);
/// Reads the text of the link /proc/<pid>/exe: strips a trailing " (deleted)". @return kInvalidArgument when empty.
[[nodiscard]] Expected<ProcessExe> parse_exe_link(std::string_view target);

// Readers.

/// @return the process ids in /proc, ascending.
[[nodiscard]] Expected<std::vector<std::int32_t>> list_processes(const SystemRoots& roots);
/// @return kNotFound when the process is gone.
[[nodiscard]] Expected<ProcessStat> read_process_stat(const SystemRoots& roots, std::int32_t pid);
[[nodiscard]] Expected<ProcessStatus> read_process_status(const SystemRoots& roots, std::int32_t pid);
/// @return kPermissionDenied for another user's process (or a kernel without I/O accounting: kNotFound).
[[nodiscard]] takt::Result<ProcessIo> read_process_io(const SystemRoots& roots, std::int32_t pid);
/// Counts the entries of /proc/<pid>/fd, stopping at @p limit. @return kPermissionDenied when it cannot be listed.
[[nodiscard]] takt::Result<std::uint64_t> count_open_files(const SystemRoots& roots, std::int32_t pid,
                                                           std::uint64_t limit);
/// @return kNotFound for a kernel thread (no executable) or a gone process, kPermissionDenied for another user's.
[[nodiscard]] Expected<ProcessExe> read_exe(const SystemRoots& roots, std::int32_t pid);
/// Reads at most 128 KiB. @return no arguments for a kernel thread.
[[nodiscard]] Expected<std::vector<std::string>> read_cmdline(const SystemRoots& roots, std::int32_t pid);
/// Reads at most 128 KiB. @return kPermissionDenied for another user's process.
[[nodiscard]] Expected<Variables> read_environ(const SystemRoots& roots, std::int32_t pid);
[[nodiscard]] takt::Result<MemInfo> read_meminfo(const SystemRoots& roots);
/// @param resource "memory", "cpu" or "io" (kInvalidArgument otherwise).
/// @return kNotFound when the kernel has no pressure stall information (before 4.20, or switched off).
[[nodiscard]] takt::Result<Pressure> read_pressure(const SystemRoots& roots, std::string_view resource);
/// @return the cgroup v2 path of the process ("/user.slice/..."); kNotFound on a cgroup v1 only system.
[[nodiscard]] Expected<std::string> read_cgroup_path(const SystemRoots& roots, std::int32_t pid);
/// @return the cgroup path systemd placed the process in (see parse_unit_cgroup_path).
[[nodiscard]] Expected<std::string> read_unit_cgroup_path(const SystemRoots& roots, std::int32_t pid);
/// Reads at most 8 MiB of /proc/<pid>/maps (enough for any real process). @return kPermissionDenied for another
///         user's process (unless root), kNotFound when it is gone.
[[nodiscard]] Expected<std::vector<DeletedMapping>> read_deleted_mappings(const SystemRoots& roots, std::int32_t pid,
                                                                          std::size_t max_files);
/// Reads /sys/fs/cgroup/<cgroup_path>/<file> (e.g. "memory.current"); "max" is UINT64_MAX.
/// @return kInvalidArgument when @p cgroup_path is not absolute or contains "..", or @p file is not a plain name.
[[nodiscard]] takt::Result<std::uint64_t> read_cgroup_value(const SystemRoots& roots, std::string_view cgroup_path,
                                                            std::string_view file);

/// Reads at most @p max_bytes of a kernel file (/proc, /sys): more is cut, not an error. Such files never block.
[[nodiscard]] Expected<std::string> read_kernel_text(const std::string& path, std::size_t max_bytes);
/// @return the Status for an errno value: kNotFound, kPermissionDenied, kNotSupported or kSystemError.
[[nodiscard]] takt::Status status_of_errno(int error) noexcept;

/// @return the kernel's clock ticks per second (the unit of utime, stime and start time).
[[nodiscard]] takt::Result<std::uint64_t> clock_ticks_per_second() noexcept;
/// @return the size of a memory page in bytes.
[[nodiscard]] takt::Result<std::uint64_t> page_size() noexcept;

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_PROC_HPP
