#include "platform/fs_head.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>

namespace house::platform {

Expected<std::string> read_head(const std::string_view path, const std::size_t count) {
    if (path.empty() || (path.front() != '/')) {
        return Expected<std::string>::failure(takt::Status::kInvalidArgument);
    }
    const std::string name{path};
    const int fd{::open(name.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    if (fd < 0) {
        const int code{errno};
        return Expected<std::string>::failure(((code == ENOENT) || (code == ENOTDIR) || (code == ELOOP))
                                                  ? takt::Status::kNotFound
                                                  : takt::Status::kSystemError);
    }
    struct stat info{};
    if (::fstat(fd, &info) != 0) {
        static_cast<void>(::close(fd));  // nothing is lost when closing fails
        return Expected<std::string>::failure(takt::Status::kSystemError);
    }
    if (!S_ISREG(info.st_mode)) {
        static_cast<void>(::close(fd));  // nothing is lost when closing fails
        return Expected<std::string>::failure(takt::Status::kInvalidArgument);
    }
    std::string head(std::min(count, kMaxHeadBytes), '\0');
    std::size_t have{0U};
    takt::Status status{takt::Status::kOk};
    // Bounded: at most head.size() bytes, and a read that returns nothing ends the loop.
    for (std::size_t pass{0U}; (have < head.size()) && (pass < kMaxHeadBytes); ++pass) {
        const ssize_t got{::read(fd, head.data() + have, head.size() - have)};
        if (got < 0) {
            if (errno != EINTR) {
                status = takt::Status::kSystemError;
                break;
            }
            continue;
        }
        if (got == 0) {
            break;
        }
        have += static_cast<std::size_t>(got);
    }
    static_cast<void>(::close(fd));  // nothing is lost when closing fails
    if (!takt::is_ok(status)) {
        return Expected<std::string>::failure(status);
    }
    head.resize(have);
    return Expected<std::string>::success(std::move(head));
}

}  // namespace house::platform
