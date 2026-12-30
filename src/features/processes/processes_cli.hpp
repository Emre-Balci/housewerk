/// @file processes_cli.hpp
/// @brief `housewerk check-processes`, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_PROCESSES_PROCESSES_CLI_HPP
#define HOUSE_FEATURES_PROCESSES_PROCESSES_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `check-processes`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_processes_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_PROCESSES_PROCESSES_CLI_HPP
