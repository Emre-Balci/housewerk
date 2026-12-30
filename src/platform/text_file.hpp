/// @file text_file.hpp
/// @brief Reading and saving a file a person edits (Housewerk's editor): only a regular file, never through a link at
///        its last component, never a FIFO that would block; saved so that a crash or a full disk leaves the old file
///        whole (a new file renamed over it, with its mode and, as root, its owner), and never over a file that changed
///        on disk since it was opened, unless the person says so. Only system calls of Linux 3.10.

#ifndef HOUSE_PLATFORM_TEXT_FILE_HPP
#define HOUSE_PLATFORM_TEXT_FILE_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "platform/expected.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

/// What a file was when it was read, to tell whether it changed since.
struct FileIdentity final {
    bool exists{false};
    std::uint64_t device{0};
    std::uint64_t inode{0};
    std::uint64_t size{0};
    std::int64_t modified_ns{0};
    std::uint32_t mode{0};  ///< the permission bits (07777)
    std::uint32_t uid{0};
    std::uint32_t gid{0};
    std::uint64_t links{0};
    bool writable{false};  ///< this process may write it (access(W_OK)); for a new file, its folder
};

/// @return whether @p now is still the file @p then described (same inode, size and modification time).
[[nodiscard]] bool same_file_state(const FileIdentity& then, const FileIdentity& now) noexcept;

/// @return what @p path is now, without following a link at its last component; exists false when it is missing.
///         kInvalidArgument for a path that is not absolute, kPermissionDenied for a link or anything but a regular
///         file, kNotFound when its folder is missing.
[[nodiscard]] Expected<FileIdentity> text_file_identity(const std::string& path);

struct TextFile final {
    std::string content;
    FileIdentity identity;
};

/// Reads @p path (absolute), at most @p max_bytes. A missing file whose folder exists reads as empty (exists false):
/// the editor makes it on the first save.
/// @return kInvalidArgument for a relative path; kPermissionDenied for a link, anything but a regular file, or a file
///         this process may not read; kResourceLimit above @p max_bytes; kNotFound when its folder is missing.
[[nodiscard]] Expected<TextFile> read_text_file(const std::string& path, std::size_t max_bytes);

/// Saves @p content to @p path, which @p opened described when it was read (exists false: a new file). Unless
/// @p overwrite_changed, a file that changed on disk since (or appeared, or went) is not touched: kAlreadyExists.
/// The new content goes to a file beside it that is renamed over it, keeping its mode (and owner and group, as root);
/// a file with several hard links, or in a folder this process may not write, is written in place instead.
/// @return kOk; kAlreadyExists (changed meanwhile); kPermissionDenied (a link or other file there now, or no right to
///         write); kSystemError (a full disk...: the old file is left as it was when the rename was the way).
[[nodiscard]] takt::Status save_text_file(const std::string& path, std::string_view content, const FileIdentity& opened,
                                          bool overwrite_changed);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_TEXT_FILE_HPP
