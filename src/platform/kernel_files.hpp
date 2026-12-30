/// @file kernel_files.hpp
/// @brief The kernel's memory files beyond /proc/meminfo: zram devices, zswap, a process's PSS, a cgroup's
///        memory.stat, and writing the few control files that free memory (drop_caches, compact_memory,
///        memory.reclaim).
///
/// Parsers are pure; readers take a SystemRoots so tests point them at a fixture tree. Only system calls of Linux
/// 3.10 are used; a file a kernel does not have is kNotFound.

#ifndef HOUSE_PLATFORM_KERNEL_FILES_HPP
#define HOUSE_PLATFORM_KERNEL_FILES_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "platform/expected.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

/// One zram device (/sys/block/zramN): a compressed block device in memory, usually swap.
struct ZramDevice final {
    std::string name;                   ///< "zram0"
    std::uint64_t disk_size{0};         ///< the size it offers
    std::uint64_t original_bytes{0};    ///< what is stored, uncompressed
    std::uint64_t compressed_bytes{0};  ///< what that compressed to
    std::uint64_t memory_used{0};       ///< the memory it takes, with its own overhead
};

/// zswap, the compressed cache in front of swap.
struct ZswapState final {
    bool present{false};  ///< the kernel has it (/sys/module/zswap)
    bool enabled{false};
};

/// The fields of mm_stat (Documentation/admin-guide/blockdev/zram.rst) that Housewerk uses, into @p device.
[[nodiscard]] bool parse_zram_mm_stat(std::string_view text, ZramDevice& device) noexcept;
/// @return the "Pss:" line of /proc/<pid>/smaps_rollup in bytes; kNotFound when there is none.
[[nodiscard]] takt::Result<std::uint64_t> parse_pss(std::string_view text) noexcept;
/// Parses a flat keyed file ("anon 1234\nfile 5678\n", as memory.stat). Lines that do not parse are skipped.
[[nodiscard]] std::vector<std::pair<std::string, std::uint64_t>> parse_flat_keyed(std::string_view text);

/// @return the zram devices in use (a disk size above 0); empty when there are none or no zram module.
[[nodiscard]] std::vector<ZramDevice> read_zram_devices(const SystemRoots& roots);
[[nodiscard]] ZswapState read_zswap(const SystemRoots& roots);
/// @return kPermissionDenied for another user's process (unless root), kNotFound before Linux 4.14.
[[nodiscard]] takt::Result<std::uint64_t> read_process_pss(const SystemRoots& roots, std::int32_t pid);
/// Reads /sys/fs/cgroup/<cgroup_path>/memory.stat.
[[nodiscard]] Expected<std::vector<std::pair<std::string, std::uint64_t>>> read_cgroup_memory_stat(
    const SystemRoots& roots, std::string_view cgroup_path);

/// @return whether this process may write the kernel control file @p absolute (see write_kernel_control): it
///         exists and access(W_OK) allows it.
[[nodiscard]] bool can_write_kernel_control(const SystemRoots& roots, std::string_view absolute);

/// Writes @p value to a kernel control file: one of /proc/sys/vm/drop_caches, /proc/sys/vm/compact_memory, or the
/// memory.reclaim of a cgroup under /sys/fs/cgroup. Nothing else is accepted (kInvalidArgument), the file is never
/// created and a link is not followed.
/// @return kOk; kPermissionDenied; kNotFound when the kernel has no such file; kResourceLimit when the kernel could
///         not do all it was asked (memory.reclaim answers EAGAIN when it reclaimed less); kSystemError otherwise.
[[nodiscard]] takt::Status write_kernel_control(const SystemRoots& roots, std::string_view absolute,
                                                std::string_view value);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_KERNEL_FILES_HPP
