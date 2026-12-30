/// @file log_growth_cli.hpp
/// @brief `housewerk log-growth`, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_LOG_GROWTH_LOG_GROWTH_CLI_HPP
#define HOUSE_FEATURES_LOG_GROWTH_LOG_GROWTH_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `log-growth`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_log_growth_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_LOG_GROWTH_LOG_GROWTH_CLI_HPP
