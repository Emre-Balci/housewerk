/// @file process_files.hpp
/// @brief More of /proc for the process check: the machine's CPU time (/proc/stat), a process's open-files limit
///        (/proc/<pid>/limits) and the sockets among its descriptors (/proc/<pid>/fd).
///
/// Parsers are pure; readers take a SystemRoots so tests point them at a fixture tree.

#ifndef HOUSE_PLATFORM_PROCESS_FILES_HPP
#define HOUSE_PLATFORM_PROCESS_FILES_HPP

#include <cstdint>
#include <string_view>
#include <vector>

#include "platform/expected.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

/// The first line of /proc/stat: CPU time of every core together, in clock ticks.
struct CpuTimes final {
    std::uint64_t total{0};  ///< user + nice + system + idle + iowait + irq + softirq + steal
    std::uint64_t idle{0};   ///< idle + iowait
    std::uint32_t cores{0};  ///< the "cpuN" lines
};

[[nodiscard]] Expected<CpuTimes> parse_cpu_times(std::string_view text);
/// @return the soft "Max open files" of a limits file; UINT64_MAX for "unlimited"; kNotFound when absent.
[[nodiscard]] takt::Result<std::uint64_t> parse_open_files_limit(std::string_view text) noexcept;
/// @return the inode of a descriptor link "socket:[12345]"; kNotFound for anything else.
[[nodiscard]] takt::Result<std::uint64_t> parse_socket_link(std::string_view target) noexcept;

[[nodiscard]] Expected<CpuTimes> read_cpu_times(const SystemRoots& roots);
[[nodiscard]] takt::Result<std::uint64_t> read_open_files_limit(const SystemRoots& roots, std::int32_t pid);
/// The socket inodes among the first @p limit descriptors of @p pid, sorted. kPermissionDenied for another user's
/// process (unless root).
[[nodiscard]] Expected<std::vector<std::uint64_t>> read_socket_inodes(const SystemRoots& roots, std::int32_t pid,
                                                                      std::uint64_t limit);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_PROCESS_FILES_HPP
