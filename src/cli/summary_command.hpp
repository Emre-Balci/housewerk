/// @file summary_command.hpp
/// @brief `housewerk summary [--json]`: this machine at a glance, and what `housewerk fleet` runs on each server.

#ifndef HOUSE_CLI_SUMMARY_COMMAND_HPP
#define HOUSE_CLI_SUMMARY_COMMAND_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `summary`. @p context must outlive the command line.
[[nodiscard]] takt::Status add_summary_command(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_SUMMARY_COMMAND_HPP
