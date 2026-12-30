/// @file restart_cli.hpp
/// @brief `housewerk check-restart`, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_RESTART_RESTART_CLI_HPP
#define HOUSE_FEATURES_RESTART_RESTART_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `check-restart`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_restart_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_RESTART_RESTART_CLI_HPP
