#include "platform/fs_birth.hpp"

// struct statx comes from the kernel's header, not the C library's (glibc before 2.28 and musl before 1.2.5 have no
// statx), and the call is made through syscall(): this file includes no <sys/stat.h>, whose struct statx would clash.
#include <fcntl.h>
#include <linux/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <vector>

namespace house::platform {

takt::Result<std::int64_t> birth_time(const std::string_view path) noexcept {
    std::vector<char> buffer(4096U);
    if (path.empty() || (path.front() != '/') || (path.size() >= buffer.size()) ||
        (path.find('\0') != std::string_view::npos)) {
        return takt::Result<std::int64_t>::failure(takt::Status::kInvalidArgument);
    }
    std::copy(path.begin(), path.end(), buffer.begin());
#if defined(SYS_statx) && defined(STATX_BTIME)
    struct statx info{};
    const long called{::syscall(SYS_statx, AT_FDCWD, buffer.data(), AT_SYMLINK_NOFOLLOW, STATX_BTIME, &info)};
    if (called != 0) {
        const int error{errno};
        takt::Status status{takt::Status::kSystemError};
        if ((error == ENOSYS) || (error == EINVAL)) {
            status = takt::Status::kNotSupported;
        } else if ((error == ENOENT) || (error == ENOTDIR)) {
            status = takt::Status::kNotFound;
        } else {
            status = takt::Status::kSystemError;
        }
        return takt::Result<std::int64_t>::failure(status);
    }
    if ((info.stx_mask & STATX_BTIME) == 0U) {
        return takt::Result<std::int64_t>::failure(takt::Status::kNotSupported);
    }
    return takt::Result<std::int64_t>::success(std::int64_t{info.stx_btime.tv_sec});
#else
    return takt::Result<std::int64_t>::failure(takt::Status::kNotSupported);
#endif
}

}  // namespace house::platform
