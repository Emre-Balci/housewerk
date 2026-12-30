/// @file output.hpp
/// @brief Writing text to a file descriptor completely, reading a line, and what a terminal is like.

#ifndef HOUSE_PLATFORM_OUTPUT_HPP
#define HOUSE_PLATFORM_OUTPUT_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "takt/core/status.hpp"

namespace house::platform {

/// Writes all of @p text to @p fd, continuing after partial writes and EINTR.
/// @return kOk; kDisconnected when the reader went away (EPIPE); kSystemError for other errors, after which part of
///         @p text may have been written.
[[nodiscard]] takt::Status write_all(int fd, std::string_view text) noexcept;

/// Ignores SIGPIPE for the whole process, so writing to a pipe whose reader went away (a program that closed its
/// stdin, `housewerk scan | head`) returns EPIPE instead of ending the program. Call once at start-up.
void ignore_broken_pipes() noexcept;

/// @return true when @p fd is a terminal (so a person may be answering prompts and reading tables).
[[nodiscard]] bool is_terminal(int fd) noexcept;

/// @return the width of the terminal @p fd in columns; 0 when it is not a terminal or does not say.
[[nodiscard]] std::uint32_t terminal_width(int fd) noexcept;

/// Reads one line from @p fd into @p line (without its newline), at most @p max_bytes; the rest of a longer line is
/// read and dropped. Reads one byte at a time, so nothing after the line is consumed.
/// @return kOk; kNotFound at the end of the input before any byte; kInterrupted when a signal arrived (the caller
///         checks its cancel flag and may call again); kSystemError.
[[nodiscard]] takt::Status read_line(int fd, std::size_t max_bytes, std::string& line);

/// Reads @p fd to its end into @p text. @return kOk; kResourceLimit when it holds more than @p max_bytes (what was
///         read is dropped); kSystemError.
[[nodiscard]] takt::Status read_all(int fd, std::size_t max_bytes, std::string& text);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_OUTPUT_HPP
