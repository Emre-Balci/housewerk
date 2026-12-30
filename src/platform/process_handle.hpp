/// @file process_handle.hpp
/// @brief Signals one process without the risk of its number being reused: a pidfd (Linux 5.3) where the kernel
///        has one, plain kill() otherwise.
///
/// Opened first, then checked (the caller compares the process's start time after open() succeeded): every signal
/// sent through an open pidfd reaches that process or nothing, even when its number goes to another one meanwhile.

#ifndef HOUSE_PLATFORM_PROCESS_HANDLE_HPP
#define HOUSE_PLATFORM_PROCESS_HANDLE_HPP

#include <cstdint>

namespace house::platform {

class ProcessHandle final {
public:
    ProcessHandle() noexcept = default;
    ~ProcessHandle();
    ProcessHandle(const ProcessHandle&) = delete;
    ProcessHandle& operator=(const ProcessHandle&) = delete;
    ProcessHandle(ProcessHandle&&) = delete;
    ProcessHandle& operator=(ProcessHandle&&) = delete;

    /// Opens a pidfd for @p pid when the kernel has them (ENOSYS and EINVAL mean it has not: kill() is used then).
    /// @return 0, or the errno of pidfd_open (ESRCH: the process is gone).
    [[nodiscard]] int open(std::int32_t pid) noexcept;
    /// Sends @p signal through the pidfd, or with kill() when there is none. @return 0 or the errno.
    [[nodiscard]] int signal(int signal_number) noexcept;
    /// @return true when signals go through a pidfd (immune to the number being reused).
    [[nodiscard]] bool pinned() const noexcept {
        return descriptor_ >= 0;
    }

private:
    std::int32_t pid_{0};
    int descriptor_{-1};
};

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_PROCESS_HANDLE_HPP
