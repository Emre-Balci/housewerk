/// @file fs_common.hpp
/// @brief Internal to the walkers (fs_walk.cpp, fs_delete.cpp): what they share. Not for other code.

#ifndef HOUSE_PLATFORM_FS_TAKT_HPP
#define HOUSE_PLATFORM_FS_TAKT_HPP

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "platform/fs_delete.hpp"
#include "takt/core/status.hpp"

namespace house::platform::detail {

/// Bounds the entries read from one folder, against a folder that keeps growing while it is read.
constexpr std::uint64_t kMaxEntriesPerFolder{10000000U};
constexpr std::uint64_t kBlockSize{512U};
/// How every folder is opened: never through a link, only as a folder, not inherited by child processes.
constexpr int kOpenFolderFlags{O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC};

[[nodiscard]] inline std::uint64_t disk_bytes(const struct stat& info) noexcept {
    return (info.st_blocks > 0) ? (static_cast<std::uint64_t>(info.st_blocks) * kBlockSize) : 0U;
}

[[nodiscard]] inline std::uint64_t logical_size(const struct stat& info) noexcept {
    return (info.st_size > 0) ? static_cast<std::uint64_t>(info.st_size) : 0U;
}

[[nodiscard]] inline bool same_file(const struct stat& left, const struct stat& right) noexcept {
    return (left.st_dev == right.st_dev) && (left.st_ino == right.st_ino);
}

/// @return true when @p info's mtime or ctime is at or after @p newer_than (0 = no age limit).
[[nodiscard]] inline bool is_newer(const struct stat& info, const std::int64_t newer_than) noexcept {
    return (newer_than > 0) && ((info.st_mtime >= newer_than) || (info.st_ctime >= newer_than));
}

/// @return true when @p info is the file @p identity recorded (device, inode, type, and for non-folders the ctime).
[[nodiscard]] bool matches_identity(const struct stat& info, const PathIdentity& identity) noexcept;

/// Checks @p path and opens its parent folder (as the path spells it, links on the way followed; the root itself is
/// examined without following anything). On success @p parent_fd is open (the caller closes it), @p name is the
/// root's name in it and @p info what it is now.
/// @return kOk; kInvalidArgument for "/" or a path that is not absolute and normalized; kNotFound when the root or
///         its parent is gone; kAlreadyExists when another file now has the root's name; kSystemError otherwise.
[[nodiscard]] takt::Status open_root(std::string_view path, const PathIdentity& identity, int& parent_fd,
                                     std::string& name, struct stat& info);

/// A file with several hard links, as far as a walk has seen it.
struct LinkedFile final {
    std::uint64_t links{0U};  ///< st_nlink
    std::uint64_t seen{0U};   ///< links met inside the tree
    std::uint64_t bytes{0U};
    std::uint64_t logical{0U};
};

/// A folder a walk has open: its descriptor, its directory stream, its name in its parent and how much of the path
/// string is its own.
struct Frame final {
    int fd{-1};
    DIR* stream{nullptr};
    std::string name;
    std::size_t path_length{0U};
    struct stat info{};
    std::uint64_t read{0U};
};

}  // namespace house::platform::detail

#endif  // HOUSE_PLATFORM_FS_TAKT_HPP
