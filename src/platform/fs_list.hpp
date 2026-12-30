/// @file fs_list.hpp
/// @brief Listing one folder: names, kinds and modification times, for code that looks for things (stale projects)
///        rather than measuring or deleting.
///
/// Reads only. The folder is opened with O_NOFOLLOW | O_DIRECTORY and each entry examined with
/// fstatat(AT_SYMLINK_NOFOLLOW), so a symbolic link is reported as a link and never followed. Uses only system
/// calls of Linux 3.10 (housewerk-light).

#ifndef HOUSE_PLATFORM_FS_LIST_HPP
#define HOUSE_PLATFORM_FS_LIST_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "takt/core/status.hpp"

namespace house::platform {

enum class EntryKind : std::uint8_t {
    kFolder,
    kFile,  ///< a regular file
    kLink,  ///< a symbolic link
    kOther  ///< socket, FIFO, device
};

struct FolderEntry final {
    std::string name;
    EntryKind kind{EntryKind::kOther};
    std::int64_t mtime{0};  ///< seconds since the epoch
};

/// Lists @p path (absolute and normalized; a symbolic link is not followed), hidden entries included, "." and ".."
/// left out, in the order the file system gives them. At most @p max_entries entries are read.
/// @return kOk; kNotFound when @p path is missing or not a folder; kInvalidArgument for a path that is not absolute
///         and normalized; kResourceLimit when there were more entries than @p max_entries (the first ones are in
///         @p entries); kSystemError (for instance no permission) otherwise.
[[nodiscard]] takt::Status list_folder(std::string_view path, std::size_t max_entries,
                                       std::vector<FolderEntry>& entries);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_FS_LIST_HPP
