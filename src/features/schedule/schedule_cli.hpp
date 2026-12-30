/// @file schedule_cli.hpp
/// @brief `housewerk schedule`, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_SCHEDULE_SCHEDULE_CLI_HPP
#define HOUSE_FEATURES_SCHEDULE_SCHEDULE_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `schedule`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_schedule_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_SCHEDULE_SCHEDULE_CLI_HPP
