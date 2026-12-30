/// @file prompt.hpp
/// @brief Asking the person at the terminal to confirm.

#ifndef HOUSE_CLI_PROMPT_HPP
#define HOUSE_CLI_PROMPT_HPP

#include <cstdint>
#include <string>
#include <string_view>

#include "cli/cli_context.hpp"

namespace house::cli {

enum class Answer : std::uint8_t {
    kYes,
    kNo,          ///< anything but y/yes, an empty line, or the end of the input
    kCancelled,   ///< Ctrl+C while waiting
    kNoTerminal,  ///< nobody to ask: stdin is not a terminal
};

/// Writes @p question to @p out and reads one line of answer from stdin into @p line (without its line end).
/// @return kYes when a line was read, whatever it says; kNo at the end of the input or on a read error; kCancelled
///         for Ctrl+C; kNoTerminal when stdin is not a terminal (nothing is written).
[[nodiscard]] Answer ask(std::string_view question, const CliContext& context, const takt::CommandOutput& out,
                         std::string& line);

/// Writes "@p question [y/N] " to @p out and reads the answer from stdin. The default is no.
[[nodiscard]] Answer confirm(std::string_view question, const CliContext& context, const takt::CommandOutput& out);

/// @return the answer of @p line: kYes for "y" or "yes" in any case, spaces around ignored; kNo otherwise.
[[nodiscard]] Answer parse_answer(std::string_view line) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_PROMPT_HPP
