/// @file fs_delete.hpp
/// @brief The only code in Housewerk that deletes files (AGENTS.md, "Safety rules").
///
/// What is deleted was planned before: the plan recorded each root's path with its device and inode
/// (identify_path()), and the user confirmed that. Deleting then:
/// - opens the root's parent and checks that the name still refers to the planned file: a root that was replaced
///   (even by a link to the same place) is refused as a whole;
/// - walks folders like fs_walk.hpp (opened without following links, read through descriptors, no other file systems,
///   bounded depth) and removes entries with unlinkat() relative to the open folder, so a name swapped for a link
///   meanwhile removes the link, never what it points to;
/// - removes a folder only after its contents, and keeps a folder that still holds anything (an entry too new for the
///   age limit, one it could not remove): that is not an error;
/// - never deletes "/".
/// The guards that decide what may be planned at all (protected paths, file system kinds, exclusions) are in core;
/// this file only makes sure that what is deleted is what was planned. Uses only system calls of Linux 3.10.

#ifndef HOUSE_PLATFORM_FS_DELETE_HPP
#define HOUSE_PLATFORM_FS_DELETE_HPP

#include <cstdint>
#include <string>
#include <string_view>

#include "platform/expected.hpp"
#include "platform/fs_walk.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

/// What a planned root is: recorded at planning, checked again before deleting.
///
/// Device and inode alone are not enough: a file system reuses the inode number of a deleted file at once, so a file
/// deleted and created again after planning can have the same pair. For a non-folder the identity also holds its
/// change time (ctime, with nanoseconds), which a new file cannot share and which also changes when the planned file
/// is changed after planning: either way it is refused. Folders do not include it, because their ctime changes
/// whenever an entry inside comes or goes (a cache in use); a folder replaced by a link is still caught by the type,
/// and a new folder at the same path is in the same place the user confirmed.
struct PathIdentity final {
    std::uint64_t device{0U};
    std::uint64_t inode{0U};
    bool folder{false};
    std::int64_t change_ns{0};  ///< ctime in nanoseconds since the epoch, for non-folders; 0 for folders
};

/// @return the identity of @p path itself (lstat: a link is identified as the link). kNotFound when it is missing;
///         kInvalidArgument for a path that is not absolute and normalized.
[[nodiscard]] takt::Result<PathIdentity> identify_path(std::string_view path) noexcept;

/// @return @p path with the folders it is in resolved as opening it resolves them (symbolic links followed), and its
///         last component as written: a link there stays the link, as the walker treats it. The guards check this
///         path as well as the spelled one, so a folder on the way that is a link (~/.cache -> /etc) cannot carry a
///         delete into a protected place. "/" for "/". kNotFound when the folder it is in is missing;
///         kInvalidArgument for a path that is not absolute and normalized; kSystemError otherwise.
[[nodiscard]] Expected<std::string> real_path_of(std::string_view path);

/// One planned root to delete.
struct DeleteTarget final {
    std::string path;       ///< absolute, normalized, not "/"
    PathIdentity identity;  ///< from identify_path() when planning
    bool keep_root{false};  ///< delete what is inside the folder and keep the folder itself
};

struct DeleteStats final {
    std::uint64_t freed_bytes{0U};  ///< space on disk of what was removed (hard links: when the last one went)
    std::uint64_t files{0U};        ///< non-folder entries removed
    std::uint64_t folders{0U};      ///< folders removed
    std::uint64_t kept{0U};         ///< entries left on purpose: too new, or a folder that is not empty
    std::uint64_t mounts{0U};       ///< folders not entered because another file system is mounted there
    std::uint64_t errors{0U};       ///< entries that could not be read or removed
    int first_error{0};
    bool too_deep{false};
    bool cancelled{false};
};

/// Deletes @p target as described above. @p options gives the age limit, the depth limit, the cancel flag and the
/// folder callback (include_root is ignored: DeleteTarget::keep_root decides).
/// @return kOk (problems inside the tree are counted in @p stats); kNotFound when the root is gone (nothing to do);
///         kAlreadyExists when another file now has the root's name (nothing was deleted); kInvalidArgument for "/",
///         a path that is not absolute and normalized, or keep_root on something that is not a folder;
///         kInterrupted when cancelled before it began.
[[nodiscard]] takt::Status delete_tree(const DeleteTarget& target, const WalkOptions& options, DeleteStats& stats);

/// Empties the regular file @p target (truncates it to 0 bytes) after checking its identity, without following a
/// link. For a log that a running service keeps open: deleting it would free nothing until the service closes it.
/// @return kOk with @p freed_bytes; the errors of delete_tree() for the identity; kInvalidArgument for a
///         non-regular file; kPermissionDenied, kSystemError from the system.
[[nodiscard]] takt::Status truncate_file(const DeleteTarget& target, std::uint64_t& freed_bytes) noexcept;

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_FS_DELETE_HPP
