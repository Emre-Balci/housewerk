/// @file tui_command.hpp
/// @brief `housewerk tui`: the terminal UI, built on bordwerk (external/bordwerk). Only in `housewerk`, not
/// `housewerk-light`.

#ifndef HOUSE_CLI_TUI_COMMAND_HPP
#define HOUSE_CLI_TUI_COMMAND_HPP

#include <string_view>

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `tui`. @p context must outlive the command line; @p program_name is a string literal.
[[nodiscard]] takt::Status add_tui_command(CliContext& context, std::string_view program_name) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_TUI_COMMAND_HPP
