#include "core/store/atomic_file.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "platform/output.hpp"
#include "platform/paths.hpp"

static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

namespace house::core {

namespace {

/// Deepest folder path accepted: far more than any real one, and the bound of the component loop.
constexpr std::size_t kMaxComponents{64U};
/// Retries of a system call that a signal interrupted, and of a temporary name that already exists.
constexpr std::uint32_t kMaxRetries{16U};
constexpr std::size_t kReadChunk{65536U};
constexpr int kOpenFolderFlags{O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC};

[[nodiscard]] takt::Status status_from_errno(const int error) noexcept {
    takt::Status status{takt::Status::kSystemError};
    if (error == ENOENT) {
        status = takt::Status::kNotFound;
    } else if ((error == EACCES) || (error == EPERM) || (error == EROFS)) {
        status = takt::Status::kPermissionDenied;
    } else if ((error == ENOTDIR) || (error == ELOOP) || (error == EISDIR) || (error == EINVAL)) {
        // A link or a file where a folder must be (O_NOFOLLOW | O_DIRECTORY gives either error), or a folder where a
        // file must be.
        status = takt::Status::kInvalidArgument;
    } else {
        // Anything else (a full disk, an I/O error) is a system error.
    }
    return status;
}

[[nodiscard]] takt::Status flush_to_disk(const int fd) noexcept {
    takt::Status status{takt::Status::kSystemError};
    for (std::uint32_t attempt{0U}; attempt < kMaxRetries; ++attempt) {
        if (::fsync(fd) == 0) {
            status = takt::Status::kOk;
            break;
        }
        if (errno != EINTR) {
            break;
        }
    }
    return status;
}

/// Splits the normalized absolute @p path into its components, at most kMaxComponents of them.
[[nodiscard]] Expected<std::vector<std::string>> split_components(const std::string_view path) {
    using Result = Expected<std::vector<std::string>>;
    const Expected<std::string> normalized{platform::normalize_path(path)};
    Result result{Result::failure(takt::Status::kInvalidArgument)};
    if (normalized.has_value()) {
        std::vector<std::string> components{};
        const std::string& text{normalized.value()};
        bool too_deep{false};
        std::size_t index{1U};  // after the leading slash
        // Each pass consumes one component and its slash, so there are at most text.size() passes.
        while ((index < text.size()) && !too_deep) {
            const std::size_t end{std::min(text.find('/', index), text.size())};
            if (components.size() >= kMaxComponents) {
                too_deep = true;
            } else {
                components.emplace_back(text, index, end - index);
                index = end + 1U;
            }
        }
        if (!too_deep) {
            result = Result::success(std::move(components));
        }
    }
    return result;
}

std::atomic<std::uint32_t> g_temp_counter{0U};

[[nodiscard]] std::string temporary_name(const std::string_view name) {
    std::string temporary{"."};
    temporary += name;
    temporary += ".tmp.";
    temporary += std::to_string(static_cast<std::uint64_t>(::getpid()));
    temporary += '.';
    temporary += std::to_string(g_temp_counter.fetch_add(1U));
    return temporary;
}

/// Writes @p content to a new file of mode @p mode in @p directory, flushed to disk. @p temporary receives its name as
/// soon as it exists, so the caller can remove it.
[[nodiscard]] takt::Status write_temporary(const FileDescriptor& directory, const std::string_view name,
                                           const std::string_view content, const mode_t mode, std::string& temporary) {
    takt::Status status{takt::Status::kAlreadyExists};
    FileDescriptor file{};
    // A name taken by another process is retried with the next counter value.
    for (std::uint32_t attempt{0U};
         (attempt < kMaxRetries) && !file.valid() && (status == takt::Status::kAlreadyExists); ++attempt) {
        const std::string candidate{temporary_name(name)};
        file = FileDescriptor{
            ::openat(directory.get(), candidate.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode)};
        if (file.valid()) {
            temporary = candidate;
            status = takt::Status::kOk;
        } else if (errno != EEXIST) {
            status = status_from_errno(errno);
        } else {
            // Taken: try the next name.
        }
    }
    if (takt::is_ok(status) && file.valid()) {
        // The mode asked for, whatever the umask says.
        status = (::fchmod(file.get(), mode & 07777U) == 0) ? takt::Status::kOk : status_from_errno(errno);
    }
    if (takt::is_ok(status)) {
        status = platform::write_all(file.get(), content);
    }
    if (takt::is_ok(status)) {
        status = flush_to_disk(file.get());
    }
    return status;
}

/// Reads what is left of @p fd into @p content, failing with kResourceLimit above @p max_bytes.
[[nodiscard]] takt::Status read_rest(const int fd, const std::size_t max_bytes, std::string& content) {
    takt::Status status{takt::Status::kOk};
    bool done{false};
    std::uint32_t interruptions{0U};
    // One pass reads a chunk or ends the loop; the file may be at most max_bytes (one more byte is read to notice
    // growth), and interruptions are counted.
    const std::size_t max_passes{(max_bytes / kReadChunk) + 2U + kMaxRetries};
    std::vector<char> chunk(kReadChunk);
    for (std::size_t pass{0U}; (pass < max_passes) && !done && takt::is_ok(status); ++pass) {
        const ssize_t count{::read(fd, chunk.data(), chunk.size())};
        if (count > 0) {
            content.append(chunk.data(), static_cast<std::size_t>(count));
            if (content.size() > max_bytes) {
                status = takt::Status::kResourceLimit;
            }
        } else if (count == 0) {
            done = true;
        } else if ((errno == EINTR) && (interruptions < kMaxRetries)) {
            ++interruptions;
        } else {
            status = status_from_errno(errno);
        }
    }
    return (done || !takt::is_ok(status)) ? status : takt::Status::kResourceLimit;
}

}  // namespace

FileDescriptor::~FileDescriptor() {
    close_now();
}

FileDescriptor::FileDescriptor(FileDescriptor&& other) noexcept : fd_{other.fd_} {
    other.fd_ = -1;
}

FileDescriptor& FileDescriptor::operator=(FileDescriptor&& other) noexcept {
    if (this != &other) {
        close_now();
        fd_ = other.fd_;
        other.fd_ = -1;
    }
    return *this;
}

void FileDescriptor::close_now() noexcept {
    if (fd_ >= 0) {
        // Nothing useful can be done when closing fails, and the descriptor is gone either way on Linux.
        static_cast<void>(::close(fd_));
        fd_ = -1;
    }
}

namespace {

/// Opens @p component of the folder open at @p parent through a link, when only root can have made or changed that
/// link: the link and the folder it is in belong to root, and neither the folder's group nor others may write it.
/// System layouts use such links (/home -> /var/home on image-based systems); a link a user could plant is refused.
/// @return the descriptor, or -1 (errno kept from the refused open when the link is not root's).
[[nodiscard]] int open_through_root_link(const int parent, const std::string& component) noexcept {
    const int refused{errno};
    struct stat link{};
    struct stat folder{};
    const bool trusted{(::fstatat(parent, component.c_str(), &link, AT_SYMLINK_NOFOLLOW) == 0) &&
                       S_ISLNK(link.st_mode) && (link.st_uid == 0U) && (::fstat(parent, &folder) == 0) &&
                       (folder.st_uid == 0U) && ((folder.st_mode & static_cast<mode_t>(S_IWGRP | S_IWOTH)) == 0U)};
    int fd{-1};
    if (trusted) {
        fd = ::openat(parent, component.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    } else {
        errno = refused;
    }
    return fd;
}

/// @return the mode of a folder made in the folder open at @p parent: 0700, private, except when root makes it in a
///         folder that root owns and everyone may read and enter (/etc, /var/lib, /var/log): then 0755, so that other
///         accounts can still read what belongs to everyone (the system's policy.json in /etc/housewerk). Files keep
///         their own modes.
[[nodiscard]] mode_t new_folder_mode(const int parent) noexcept {
    struct stat folder{};
    if (::fstat(parent, &folder) != 0) {
        return folder_mode_for(false, 1U, 0U);
    }
    return folder_mode_for(::geteuid() == 0U, static_cast<std::uint32_t>(folder.st_uid),
                           static_cast<std::uint32_t>(folder.st_mode));
}

/// Opens the folder @p component of the folder open at @p parent: through a link only root can have made, and made
/// (new_folder_mode()) when it is missing and @p create is set. @return the descriptor, or -1 with errno set.
[[nodiscard]] int open_component(const int parent, const std::string& component, const bool create) noexcept {
    int next{::openat(parent, component.c_str(), kOpenFolderFlags)};
    if ((next < 0) && ((errno == ELOOP) || (errno == ENOTDIR))) {
        next = open_through_root_link(parent, component);
    }
    if ((next < 0) && (errno == ENOENT) && create) {
        // A concurrent creator may win: EEXIST is fine, the open below then finds the folder.
        const mode_t mode{new_folder_mode(parent)};
        const bool made{::mkdirat(parent, component.c_str(), mode) == 0};
        if (made || (errno == EEXIST)) {
            next = ::openat(parent, component.c_str(), kOpenFolderFlags);
        }
        if (made && (next >= 0)) {
            // The umask (sudo's may be 077) must not take back what everyone needs to read: set it on the folder
            // just opened, never through its name.
            static_cast<void>(::fchmod(next, mode));
        }
    }
    return next;
}

}  // namespace

mode_t folder_mode_for(const bool root, const std::uint32_t parent_owner, const std::uint32_t parent_mode) noexcept {
    constexpr mode_t kPrivate{0700};
    constexpr mode_t kShared{0755};
    constexpr std::uint32_t kEveryone{static_cast<std::uint32_t>(S_IROTH | S_IXOTH)};
    const bool shared{root && (parent_owner == 0U) && ((parent_mode & kEveryone) == kEveryone)};
    return shared ? kShared : kPrivate;
}

Expected<FileDescriptor> open_folder(const std::string_view folder, const bool create) {
    using Result = Expected<FileDescriptor>;
    const Expected<std::vector<std::string>> components{split_components(folder)};
    Result result{Result::failure(takt::Status::kInvalidArgument)};
    if (!components.has_value()) {
        result = Result::failure(components.status());
    } else {
        FileDescriptor current{::open("/", kOpenFolderFlags)};
        takt::Status status{current.valid() ? takt::Status::kOk : takt::Status::kSystemError};
        for (const std::string& component : components.value()) {
            if (!takt::is_ok(status)) {
                break;
            }
            const int next{open_component(current.get(), component, create)};
            if (next < 0) {
                status = status_from_errno(errno);
            } else {
                current = FileDescriptor{next};
            }
        }
        if (takt::is_ok(status)) {
            result = Result::success(std::move(current));
        } else {
            result = Result::failure(status);
        }
    }
    return result;
}

takt::Status ensure_folder(const std::string_view folder) {
    const Expected<FileDescriptor> opened{open_folder(folder, true)};
    return opened.status();
}

takt::Status write_file_atomically(const std::string_view path, const std::string_view content, const mode_t mode) {
    const Expected<std::string> normalized{platform::normalize_path(path)};
    const std::string_view name{normalized.has_value() ? platform::name_of(normalized.value()) : std::string_view{}};
    takt::Status status{normalized.has_value() && name.empty() ? takt::Status::kInvalidArgument : normalized.status()};
    if (takt::is_ok(status)) {
        Expected<FileDescriptor> folder{open_folder(platform::parent_of(normalized.value()), true)};
        status = folder.status();
        if (folder.has_value()) {
            const FileDescriptor directory{folder.take()};
            std::string temporary{};
            status = write_temporary(directory, name, content, mode, temporary);
            if (takt::is_ok(status) &&
                (::renameat(directory.get(), temporary.c_str(), directory.get(), std::string{name}.c_str()) != 0)) {
                status = status_from_errno(errno);
            }
            if (takt::is_ok(status)) {
                status = flush_to_disk(directory.get());
            } else if (!temporary.empty()) {
                // The temporary file never replaced anything: remove it. The result of that is not needed.
                static_cast<void>(::unlinkat(directory.get(), temporary.c_str(), 0));
            } else {
                // No temporary file was made.
            }
        }
    }
    return status;
}

Expected<std::string> read_small_file(const std::string_view path, const std::size_t max_bytes) {
    using Result = Expected<std::string>;
    const std::string path_text{path};
    takt::Status status{takt::Status::kInvalidArgument};
    std::string content{};
    if (!path_text.empty() && (path_text.find('\0') == std::string::npos)) {
        // O_NONBLOCK: opening a FIFO with nobody writing would wait forever. Regular files ignore it.
        const FileDescriptor file{::open(path_text.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
        struct stat info{};
        if (!file.valid()) {
            status = status_from_errno(errno);
        } else if (::fstat(file.get(), &info) != 0) {
            status = takt::Status::kSystemError;
        } else if (!S_ISREG(info.st_mode)) {
            status = takt::Status::kInvalidArgument;
        } else if ((info.st_size < 0) || (static_cast<std::uint64_t>(info.st_size) > max_bytes)) {
            status = takt::Status::kResourceLimit;
        } else {
            status = read_rest(file.get(), max_bytes, content);
        }
    }
    return takt::is_ok(status) ? Result::success(std::move(content)) : Result::failure(status);
}

}  // namespace house::core
