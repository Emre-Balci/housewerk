/// @file mounts.hpp
/// @brief The mounted file systems, what kind each is, and their free space.
///
/// Housewerk walks and deletes only on local file systems (and tmpfs). Everything else is refused by the walker and the
/// guards: pseudo file systems (/proc, /sys), network shares (another machine's files), Windows drives inside WSL,
/// read-only images (snaps), container layers, and any type it does not know.

#ifndef HOUSE_PLATFORM_MOUNTS_HPP
#define HOUSE_PLATFORM_MOUNTS_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/expected.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

enum class FsKind : std::uint8_t {
    kLocal,      ///< a disk file system: ext4, xfs, btrfs, zfs, f2fs, vfat, ntfs3...
    kTemporary,  ///< tmpfs, ramfs: memory, but a place caches and /tmp live
    kImage,      ///< read-only images: squashfs (snaps), iso9660, erofs
    kOverlay,    ///< overlay, aufs: container layers, managed by their engine
    kNetwork,    ///< nfs, cifs, sshfs...: another machine's files
    kForeign,    ///< Windows drives in WSL (9p, drvfs), VM shared folders, FUSE file systems of other kinds
    kPseudo,     ///< proc, sysfs, cgroup, devpts...: not files at all
    kUnknown,    ///< a type this table does not list: treated as not walkable
};

/// @return the kind of the file system type @p type (the third field after " - " in mountinfo).
[[nodiscard]] FsKind classify_fs_type(std::string_view type) noexcept;

/// @return true when Housewerk may measure and delete on a file system of @p kind (local and temporary ones).
[[nodiscard]] bool is_walkable(FsKind kind) noexcept;

[[nodiscard]] std::string_view to_string(FsKind kind) noexcept;

/// One line of /proc/self/mountinfo.
struct Mount final {
    std::uint32_t id{0U};
    std::uint32_t parent_id{0U};
    std::uint64_t device{0U};  ///< as st_dev of the files on it (makedev(major, minor))
    std::string root;          ///< the part of the file system mounted here ("/" for the whole)
    std::string mount_point;   ///< unescaped
    std::string type;
    std::string source;     ///< "/dev/sda1", "server:/export", "tmpfs"...
    bool read_only{false};  ///< the mount or the file system is read-only
    FsKind kind{FsKind::kUnknown};
};

/// Parses mountinfo text. Octal escapes (\040 for a space) are undone. Malformed lines are skipped.
[[nodiscard]] std::vector<Mount> parse_mountinfo(std::string_view text);

/// @return the mounts of this process's mount namespace (<prefix>/proc/self/mountinfo); kNotFound when it cannot be
///         read.
[[nodiscard]] Expected<std::vector<Mount>> read_mounts(const SystemRoots& roots);

/// @return the mount that holds @p path (normalized, absolute): the one with the longest mount point containing it;
///         of several at the same point, the last mounted. nullptr when none does (an empty list).
[[nodiscard]] const Mount* mount_of(const std::vector<Mount>& mounts, std::string_view path) noexcept;

/// The local file systems, each once (by device): what DiskCleaner called the fixed drives. For a file system mounted
/// at several places the whole one (root "/") at the shortest mount point is kept. Sorted by mount point.
[[nodiscard]] std::vector<Mount> local_file_systems(const std::vector<Mount>& mounts);

struct Space final {
    std::uint64_t total{0U};
    std::uint64_t free{0U};       ///< free blocks, including those reserved for root
    std::uint64_t available{0U};  ///< free blocks an unprivileged user may use
};

/// @return the size and free space of the file system holding @p path (statvfs).
[[nodiscard]] takt::Result<Space> space_of(std::string_view path) noexcept;

/// @return the device (st_dev) of @p path itself, without following a final symbolic link.
[[nodiscard]] takt::Result<std::uint64_t> device_of(std::string_view path) noexcept;

/// @return true inside Windows Subsystem for Linux (its interop entry, or "microsoft" in the kernel's version text).
[[nodiscard]] bool is_wsl(const SystemRoots& roots);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_MOUNTS_HPP
