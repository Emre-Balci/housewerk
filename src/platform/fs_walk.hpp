/// @file fs_walk.hpp
/// @brief Walking a file tree to measure what deleting it would free.
///
/// The walk is the one AGENTS.md's safety rules describe, and the delete walk (fs_delete.hpp) shares its rules:
/// - each folder is opened with O_NOFOLLOW | O_DIRECTORY and read through its descriptor; entries are examined with
///   fstatat(AT_SYMLINK_NOFOLLOW) relative to it, so a name swapped for a link meanwhile is seen as the link;
/// - a symbolic link is counted as itself and never followed;
/// - a folder on another device than the root (a mount point) is not entered;
/// - depth is bounded (WalkOptions::max_depth), and so are the descriptors open at once (one per level);
/// - with an age limit, an entry counts only when both its mtime and its ctime are older than the limit: unpacking an
///   archive keeps old mtimes but sets new ctimes, so freshly unpacked files count as new.
/// Sizes are space on disk (st_blocks * 512). A file with several hard links frees its space only when every link is
/// deleted: the walk counts it as freed only if it meets all of its links inside the tree, and as shared otherwise.
/// Uses only system calls of Linux 3.10 (housewerk-light).

#ifndef HOUSE_PLATFORM_FS_WALK_HPP
#define HOUSE_PLATFORM_FS_WALK_HPP

#include <atomic>
#include <cstdint>
#include <functional>
#include <string_view>

#include "takt/core/status.hpp"

static_assert(std::atomic<bool>::is_always_lock_free);

namespace house::platform {

struct WalkOptions final {
    /// Seconds since the epoch: an entry whose mtime or ctime is at or after it is left alone (not counted, not
    /// deleted, and a folder holding one is kept). 0 = no age limit.
    std::int64_t newer_than{0};
    /// Folders below the root that may be entered. Deeper ones are left alone and the walk reports too_deep.
    std::uint32_t max_depth{64U};
    /// Whether the root folder itself counts (Delete removes it; DeleteContents keeps it).
    bool include_root{true};
    /// When it turns true, the walk stops before the next entry and reports cancelled.
    const std::atomic<bool>* cancel{nullptr};
    /// Sockets, FIFOs and device files are left alone (counted as kept): in /tmp they belong to running programs
    /// (an ssh-agent's socket of a long session is old by any age limit).
    bool keep_special{false};
    /// Called with each folder's path as the walk enters it, on the walking thread. The caller throttles.
    std::function<void(std::string_view)> on_folder;
};

struct TreeStats final {
    std::uint64_t bytes{0U};          ///< space on disk that deleting the counted entries would free
    std::uint64_t logical_bytes{0U};  ///< the sizes the counted files report
    std::uint64_t shared_bytes{0U};   ///< files with hard links outside the tree: deleting them frees nothing
    std::uint64_t files{0U};          ///< counted non-folder entries (files, links, sockets...)
    std::uint64_t folders{0U};        ///< counted folders
    std::uint64_t newer{0U};          ///< entries left alone because of the age limit
    std::uint64_t mounts{0U};         ///< folders not entered because another file system is mounted there
    std::uint64_t errors{0U};         ///< entries or folders that could not be read
    int first_error{0};               ///< errno of the first error
    bool too_deep{false};
    bool cancelled{false};

    /// @return true when the numbers cover the whole tree.
    [[nodiscard]] bool complete() const noexcept {
        return (errors == 0U) && !too_deep && !cancelled;
    }
};

/// Measures @p path (absolute and normalized): a folder with everything below it, or a single file or link.
/// @return kOk (problems inside the tree are counted in @p stats); kNotFound when @p path does not exist;
///         kInvalidArgument when it is not an absolute normalized path; kInterrupted when cancelled before it began.
[[nodiscard]] takt::Status measure_tree(std::string_view path, const WalkOptions& options, TreeStats& stats);

/// @return the modification time (mtime, seconds since the epoch) of @p path itself, a link as the link: for keeping
///         the newest entries of a folder. kNotFound when it is missing; kInvalidArgument for a path that is not
///         absolute or too long.
[[nodiscard]] takt::Result<std::int64_t> modification_time(std::string_view path) noexcept;

/// @return the owner (uid) of @p path itself, a link as the link. kNotFound when it is missing; kInvalidArgument for
///         a path that is not absolute or too long.
[[nodiscard]] takt::Result<std::uint32_t> owner_of(std::string_view path) noexcept;

/// @return the permission bits (07777) of @p path when it is a regular file, not following a link: kInvalidArgument
///         for anything else (a link, a folder), kNotFound when it is missing.
[[nodiscard]] takt::Result<std::uint32_t> regular_file_mode(std::string_view path) noexcept;

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_FS_WALK_HPP
