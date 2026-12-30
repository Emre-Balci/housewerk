/// @file trash.hpp
/// @brief The freedesktop.org trash (Trash specification 1.0): choosing the trash of a file, preparing it, and moving
///        a file into it.
///
/// A file is moved with renameat(), never copied: a trash on another file system than the file is not used, so
/// moving to the trash is instant and frees no space until the trash is emptied. The trash of a file is
/// - the home trash ($XDG_DATA_HOME/Trash) when the file is on the same file system as it;
/// - otherwise the trash at the top directory of the file's mount: $topdir/.Trash/$uid when $topdir/.Trash is a real
///   folder (not a link) with the sticky bit, else $topdir/.Trash-$uid.
/// There is none on a file system that Housewerk does not walk (network shares, pseudo and read-only image file
/// systems). Every folder made is mode 0700 and never entered through a link; a topdir trash must belong to the user.
/// The only thing this file ever removes is the .trashinfo it has just created, when moving fails. Uses only system
/// calls of Linux 3.10.

#ifndef HOUSE_PLATFORM_TRASH_HPP
#define HOUSE_PLATFORM_TRASH_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "platform/expected.hpp"
#include "platform/fs_delete.hpp"
#include "platform/mounts.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

/// One trash: the folder that holds files/ and info/.
struct TrashLocation final {
    std::string folder;
    /// The top directory of the mount for a trash on another file system than the home; empty for the home trash.
    /// Paths in .trashinfo are relative to it, as the specification says.
    std::string topdir;
    /// $topdir/.Trash/$uid (the administrator made .Trash): the folder's parent is not created.
    bool shared{false};
    /// The user the trash is for. A topdir trash must belong to this uid.
    std::uint32_t uid{0U};
};

/// What decides the trash of one file.
struct TrashChoice final {
    std::string root_path;          ///< the file to move: absolute, normalized
    std::uint64_t root_device{0U};  ///< st_dev of the file itself
    std::string home_trash;         ///< $XDG_DATA_HOME/Trash of the user; empty when there is no home
    std::uint64_t home_device{0U};  ///< st_dev of the file system the home trash is (or would be) on; 0 unknown
    std::uint32_t uid{0U};
};

/// Says whether $topdir/.Trash is usable: a real folder, not a link, with the sticky bit.
using SharedTrashCheck = std::function<bool(std::string_view topdir)>;

/// Chooses the trash for @p choice (see the file comment). Makes no system call but through @p shared_usable.
/// @return the location; kNotSupported when the file system is not one Housewerk walks, or when the mount of the file
///         cannot be found in @p mounts.
[[nodiscard]] Expected<TrashLocation> choose_trash(const TrashChoice& choice, const std::vector<Mount>& mounts,
                                                   const SharedTrashCheck& shared_usable);

/// The real check of $topdir/.Trash (lstat).
[[nodiscard]] bool shared_trash_usable(std::string_view topdir);

/// @return the device of @p path, or of its nearest existing parent folder when it does not exist yet (the home trash
///         before its first use); kNotFound when none can be examined.
[[nodiscard]] takt::Result<std::uint64_t> nearest_device(std::string_view path);

/// @return @p text with every byte but unreserved characters and '/' written as %XX (upper case hex): the value of
///         `Path=` in a .trashinfo.
[[nodiscard]] std::string percent_encode_path(std::string_view text);

/// @return the text of a .trashinfo: `[Trash Info]`, `Path=` (@p path encoded) and `DeletionDate=` (@p deletion_time
///         as local time, YYYY-MM-DDThh:mm:ss).
[[nodiscard]] std::string make_trash_info(std::string_view path, std::int64_t deletion_time);

/// Creates what is missing of @p trash (its folder, files/ and info/, mode 0700), never entering a link at the
/// levels it is responsible for (the trash folder, and its parent for a shared one, files/, info/).
/// @return kOk; kPermissionDenied when a topdir trash is not owned by its user or cannot be made; kInvalidArgument
///         when one of those levels is a link or not a folder; kNotFound when .Trash of a shared trash is missing.
[[nodiscard]] takt::Status prepare_trash(const TrashLocation& trash);

/// Moves the planned root @p target into @p trash. The root's parent is opened and the root's identity checked
/// exactly as delete_tree() does, and a link as the root is moved as the link. A free name `<name>`, `<name>.2`... is
/// taken by creating info/<name>.trashinfo exclusively; the root is then renamed to files/<name>.
/// @param deletion_time seconds since the epoch, written as local time.
/// @param trashed_name set to the name it has in files/ (empty on failure).
/// @return kOk; kNotFound when the root is gone; kAlreadyExists when another file now has its name; kInvalidArgument
///         for "/", a path that is not absolute and normalized, keep_root, or a root that holds the trash or lies in
///         it; kNotSupported when the trash is on another file system (the file is never copied); kPermissionDenied
///         or kSystemError otherwise. On failure the root is where it was.
[[nodiscard]] takt::Status move_to_trash(const DeleteTarget& target, const TrashLocation& trash,
                                         std::int64_t deletion_time, std::string& trashed_name);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_TRASH_HPP
