/// @file raw_terminal.hpp
/// @brief A terminal in raw mode for a full-screen program drawn by Housewerk itself (the editor): every key reaches
/// the
///        program (Ctrl+S and Ctrl+Q too, no echo, no line editing), the screen is the terminal's alternate one, and
///        both are restored when it ends. Only system calls of Linux 3.10.

#ifndef HOUSE_PLATFORM_RAW_TERMINAL_HPP
#define HOUSE_PLATFORM_RAW_TERMINAL_HPP

#include <termios.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

#include "takt/core/status.hpp"

namespace house::platform {

class RawTerminal final {
public:
    RawTerminal() noexcept = default;
    /// Restores the terminal if enter() succeeded.
    ~RawTerminal();
    RawTerminal(const RawTerminal&) = delete;
    RawTerminal& operator=(const RawTerminal&) = delete;
    RawTerminal(RawTerminal&&) = delete;
    RawTerminal& operator=(RawTerminal&&) = delete;

    /// Puts the terminal of @p input (stdin) in raw mode and switches @p output (stdout) to the alternate screen.
    /// Ctrl+C, Ctrl+Z and Ctrl+\ then arrive as keys; SIGTERM and SIGHUP still reach the program.
    /// @return kOk; kInvalidArgument when @p input is not a terminal; kSystemError.
    [[nodiscard]] takt::Status enter(int input, int output) noexcept;
    /// Leaves the alternate screen and restores the terminal's settings. Safe to call more than once.
    void restore() noexcept;

private:
    int input_{-1};
    int output_{-1};
    bool active_{false};
    termios saved_{};
};

/// @return the terminal's size in @p rows and @p columns; false when @p fd is not a terminal or it does not say.
[[nodiscard]] bool terminal_size(int fd, std::uint32_t& rows, std::uint32_t& columns) noexcept;

/// Waits at most @p timeout for input on @p fd and appends what is there (at most @p max_bytes) to @p bytes.
/// @return kOk when something was read; kTimeout; kInterrupted for a signal; kDisconnected at the end of the input.
[[nodiscard]] takt::Status read_input(int fd, std::chrono::milliseconds timeout, std::size_t max_bytes,
                                      std::string& bytes);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_RAW_TERMINAL_HPP
