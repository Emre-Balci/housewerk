/// @file store_commands.hpp
/// @brief The commands about the user's own files: `exclusions`, `custom-items` and `history`.

#ifndef HOUSE_CLI_STORE_COMMANDS_HPP
#define HOUSE_CLI_STORE_COMMANDS_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `exclusions`. @p context must outlive the command line.
[[nodiscard]] takt::Status add_exclusions_command(CliContext& context) noexcept;
/// Registers `custom-items`.
[[nodiscard]] takt::Status add_custom_items_command(CliContext& context) noexcept;
/// Registers `history`.
[[nodiscard]] takt::Status add_history_command(CliContext& context) noexcept;

/// Registers the three. @return the first error.
[[nodiscard]] takt::Status add_store_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_STORE_COMMANDS_HPP
