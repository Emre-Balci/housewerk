#include "platform/process_handle.hpp"

#include <sys/syscall.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>

namespace house::platform {

ProcessHandle::~ProcessHandle() {
    if (descriptor_ >= 0) {
        static_cast<void>(::close(descriptor_));  // whoever wrote has checked the writes
    }
}

int ProcessHandle::open(const std::int32_t pid) noexcept {
    pid_ = pid;
    if (descriptor_ >= 0) {
        static_cast<void>(::close(descriptor_));  // whoever wrote has checked the writes
        descriptor_ = -1;
    }
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    const long opened{::syscall(SYS_pidfd_open, static_cast<long>(pid), 0L)};
    if (opened >= 0) {
        descriptor_ = static_cast<int>(opened);
        return 0;
    }
    const int code{errno};
    // Older kernels (and seccomp filters that hide the call) answer ENOSYS; a few EINVAL or EPERM: use kill().
    return ((code == ENOSYS) || (code == EINVAL) || (code == EPERM)) ? 0 : code;
#else
    return 0;
#endif
}

int ProcessHandle::signal(const int signal_number) noexcept {
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    if (descriptor_ >= 0) {
        const long sent{::syscall(SYS_pidfd_send_signal, static_cast<long>(descriptor_),
                                  static_cast<long>(signal_number), nullptr, 0L)};
        return (sent == 0) ? 0 : errno;
    }
#endif
    return (::kill(pid_, signal_number) == 0) ? 0 : errno;
}

}  // namespace house::platform
