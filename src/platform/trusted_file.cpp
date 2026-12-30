#include "platform/trusted_file.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <string>
#include <utility>

#include "takt/core/status.hpp"

namespace house::platform {

namespace {

/// Reads of one file: enough rounds for max_bytes in the smallest chunk read() may return, plus EINTR retries.
constexpr std::size_t kMaxReadRounds{1U << 20U};

[[nodiscard]] takt::Status open_error(const int error) noexcept {
    takt::Status status{takt::Status::kSystemError};
    if ((error == ENOENT) || (error == ENOTDIR)) {
        status = takt::Status::kNotFound;
    } else if ((error == ELOOP) || (error == EACCES) || (error == EPERM)) {
        status = takt::Status::kPermissionDenied;
    } else {
        // kSystemError.
    }
    return status;
}

/// Opens @p path and checks it is a root-owned regular file of at most @p max_bytes. On success @p fd is open.
[[nodiscard]] takt::Status open_checked(const std::string& path, const std::size_t max_bytes, int& fd) noexcept {
    // O_NOFOLLOW: a link is refused (ELOOP); O_NONBLOCK: a FIFO in its place cannot make the open wait.
    fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return open_error(errno);
    }
    struct stat info{};
    takt::Status status{takt::Status::kOk};
    if (::fstat(fd, &info) != 0) {
        status = takt::Status::kSystemError;
    } else if (!is_root_owned_mode(std::uint32_t{info.st_uid}, std::uint32_t{info.st_mode})) {
        status = takt::Status::kPermissionDenied;
    } else if ((info.st_size < 0) || (static_cast<std::uint64_t>(info.st_size) > max_bytes)) {
        status = takt::Status::kResourceLimit;
    } else {
        // Readable.
    }
    if (!takt::is_ok(status)) {
        static_cast<void>(::close(fd));  // nothing is lost when closing fails
        fd = -1;
    }
    return status;
}

/// Reads what is left of @p fd into @p content: kResourceLimit when it holds more than @p max_bytes.
[[nodiscard]] takt::Status read_all(const int fd, const std::size_t max_bytes, std::string& content) {
    content.resize(max_bytes + 1U);
    std::size_t used{0U};
    bool done{false};
    takt::Status status{takt::Status::kOk};
    for (std::size_t round{0U}; !done && (round < kMaxReadRounds); ++round) {
        const ssize_t count{::read(fd, &content[used], content.size() - used)};
        if (count > 0) {
            used += static_cast<std::size_t>(count);
            done = used == content.size();
        } else if ((count < 0) && (errno == EINTR)) {
            // Interrupted: read again.
        } else {
            done = true;
            if (count < 0) {
                status = takt::Status::kSystemError;
            }
        }
    }
    if (!done) {
        status = takt::Status::kSystemError;
    } else if (takt::is_ok(status) && (used > max_bytes)) {
        // It grew after fstat.
        status = takt::Status::kResourceLimit;
    } else {
        content.resize(used);
    }
    return status;
}

}  // namespace

bool is_root_owned_mode(const std::uint32_t owner, const std::uint32_t mode) noexcept {
    return (owner == 0U) && S_ISREG(mode) && ((mode & static_cast<std::uint32_t>(S_IWGRP | S_IWOTH)) == 0U);
}

Expected<std::string> read_root_owned_file(const std::string_view path, const std::size_t max_bytes) {
    if (path.empty() || (path.front() != '/') || (path.find('\0') != std::string_view::npos)) {
        return Expected<std::string>::failure(takt::Status::kInvalidArgument);
    }
    int fd{-1};
    takt::Status status{open_checked(std::string{path}, max_bytes, fd)};
    std::string content{};
    if (takt::is_ok(status)) {
        status = read_all(fd, max_bytes, content);
        static_cast<void>(::close(fd));  // nothing is lost when closing fails
    }
    if (!takt::is_ok(status)) {
        return Expected<std::string>::failure(status);
    }
    return Expected<std::string>::success(std::move(content));
}

bool folder_closed_to_us(const std::string_view folder) {
    const std::string path{folder};
    return (::access(path.c_str(), X_OK) != 0) && (errno == EACCES);
}

}  // namespace house::platform
