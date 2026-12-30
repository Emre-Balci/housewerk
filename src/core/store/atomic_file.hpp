/// @file atomic_file.hpp
/// @brief Housewerk's own files, written so that a crash or a full disk never leaves half a file, and read so that a
///        file someone else controls cannot hurt (a FIFO does not block, a huge file is refused).
///
/// Folders are walked from "/" with openat(O_DIRECTORY | O_NOFOLLOW), one component at a time: a component that is a
/// symbolic link is refused unless only root can have made it, so another user cannot redirect what root writes into
/// their own folder. Uses only system
/// calls of Linux 3.10.

#ifndef HOUSE_CORE_STORE_ATOMIC_FILE_HPP
#define HOUSE_CORE_STORE_ATOMIC_FILE_HPP

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "platform/expected.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// Owns a file descriptor and closes it. Not copyable.
class FileDescriptor final {
public:
    FileDescriptor() noexcept = default;
    explicit FileDescriptor(int fd) noexcept : fd_{fd} {}
    ~FileDescriptor();
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    FileDescriptor(FileDescriptor&& other) noexcept;
    FileDescriptor& operator=(FileDescriptor&& other) noexcept;

    [[nodiscard]] int get() const noexcept {
        return fd_;
    }
    [[nodiscard]] bool valid() const noexcept {
        return fd_ >= 0;
    }

private:
    void close_now() noexcept;

    int fd_{-1};
};

/// Opens the folder @p folder (absolute) component by component from "/", never through a link that anyone but root
/// could have made: a link is followed only when it and the folder it is in belong to root and that folder is not
/// writable by its group or others (/home -> /var/home); any other link is refused. With @p create, each missing
/// component is made with mode 0700, or 0755 when root makes it in a root-owned folder everyone may read (/etc,
/// /var/lib, /var/log), so that the system's folders stay readable for every account.
/// @return the descriptor of the folder; kInvalidArgument for a path that is not absolute and free of "..", deeper
///         than 64 components, or with a component that is a link or not a folder; kNotFound when a component is
///         missing and @p create is false; kPermissionDenied; kSystemError.
[[nodiscard]] Expected<FileDescriptor> open_folder(std::string_view folder, bool create);

/// @return the mode open_folder() gives a folder it makes in a folder owned by @p parent_owner with @p parent_mode:
///         0755 when this process is @p root and the folder is root's and readable and enterable by everyone, else
///         0700.
[[nodiscard]] mode_t folder_mode_for(bool root, std::uint32_t parent_owner, std::uint32_t parent_mode) noexcept;

/// Makes @p folder and its missing parents (modes as open_folder()), refusing a link as any component. kOk when it
/// exists.
[[nodiscard]] takt::Status ensure_folder(std::string_view folder);

/// Writes @p content to @p path: the parent folders are made when missing (see ensure_folder), the content goes to a
/// new file of the given @p mode in the same folder, is flushed to disk, and replaces @p path by a rename, so a reader
/// sees the old file or the new one, never a mix. The temporary file is removed on failure.
/// @return kOk; kInvalidArgument for a bad path, a link in the folders or a folder at @p path; kPermissionDenied;
///         kSystemError (a full disk, for instance).
[[nodiscard]] takt::Status write_file_atomically(std::string_view path, std::string_view content, mode_t mode);

/// Reads the whole file @p path, which must be a regular file of at most @p max_bytes. It is opened without following
/// a link and without blocking, so a FIFO or a device someone put there is refused, not waited for.
/// @return kNotFound when it is missing; kInvalidArgument when it is not a regular file; kResourceLimit when it is
///         larger than @p max_bytes; kPermissionDenied; kSystemError.
[[nodiscard]] Expected<std::string> read_small_file(std::string_view path, std::size_t max_bytes);

}  // namespace house::core

#endif  // HOUSE_CORE_STORE_ATOMIC_FILE_HPP
