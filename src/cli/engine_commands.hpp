/// @file engine_commands.hpp
/// @brief The commands of the cleaner itself: `scan`, `plan`, `clean` and `interactive`.

#ifndef HOUSE_CLI_ENGINE_COMMANDS_HPP
#define HOUSE_CLI_ENGINE_COMMANDS_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `scan`. @p context must outlive the command line.
[[nodiscard]] takt::Status add_scan_command(CliContext& context) noexcept;

/// Registers `plan` and `clean`. @p context must outlive the command line.
[[nodiscard]] takt::Status add_clean_commands(CliContext& context) noexcept;

/// Registers `interactive`. @p context must outlive the command line.
[[nodiscard]] takt::Status add_interactive_command(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_ENGINE_COMMANDS_HPP
