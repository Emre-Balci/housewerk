/// @file child_process.hpp
/// @brief A program kept running with a line-based conversation over its stdin and stdout: the window's link to an
///        engine in another process (`housewerk serve --stdio`, through pkexec or ssh). The child gets its own process
///        group, default signal handling, no inherited descriptors besides stdin, stdout and stderr (stderr is
///        shared, so pkexec's and ssh's own messages reach the terminal the window was started from).

#ifndef HOUSE_PLATFORM_CHILD_PROCESS_HPP
#define HOUSE_PLATFORM_CHILD_PROCESS_HPP

#include <sys/types.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "platform/environment.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

class ChildProcess final {
public:
    /// The longest line read; a longer one ends the conversation (kResourceLimit).
    static constexpr std::size_t kMaxLine{std::size_t{64U} << 20U};

    ChildProcess() noexcept = default;
    /// Ends the program if it still runs (SIGTERM to its group, SIGKILL after @p grace of terminate()).
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;
    ChildProcess(ChildProcess&&) = delete;
    ChildProcess& operator=(ChildProcess&&) = delete;

    /// Starts @p arguments (arguments[0] an absolute path) with exactly @p environment.
    /// @return kOk; kAlreadyRunning; kInvalidArgument for no program or a relative one; kSystemError.
    [[nodiscard]] takt::Status start(const std::vector<std::string>& arguments, const Variables& environment);

    /// Writes @p line and a newline to the program's stdin. @return kOk; kDisconnected when it closed it. A program
    /// that has just ended can still take a write (kOk): the kernel may release its stdin a moment after its stdout,
    /// so the line only fills the pipe; read_line() reports the end (kDisconnected) either way.
    [[nodiscard]] takt::Status write_line(std::string_view line);

    /// Reads the next line of the program's stdout (without its newline), waiting at most @p timeout.
    /// @return kOk; kTimeout when no whole line came in time; kDisconnected at the end of its output;
    ///         kResourceLimit for a line longer than kMaxLine.
    [[nodiscard]] takt::Status read_line(std::chrono::milliseconds timeout, std::string& line);

    /// Closes the program's stdin (it sees the end of its requests), waits up to @p grace for it to end, then ends
    /// its process group (SIGTERM, then SIGKILL). Safe to call more than once.
    void terminate(std::chrono::milliseconds grace = std::chrono::seconds{2}) noexcept;

    [[nodiscard]] bool running() const noexcept {
        return pid_ > 0;
    }

private:
    [[nodiscard]] bool take_line(std::string& line);
    [[nodiscard]] bool reap(int options) noexcept;

    pid_t pid_{-1};
    int input_{-1};   ///< our end of its stdin
    int output_{-1};  ///< our end of its stdout
    std::string buffer_;
    bool ended_{false};
};

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_CHILD_PROCESS_HPP
