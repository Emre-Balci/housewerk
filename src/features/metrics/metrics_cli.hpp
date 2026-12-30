/// @file metrics_cli.hpp
/// @brief `housewerk metrics`, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_METRICS_METRICS_CLI_HPP
#define HOUSE_FEATURES_METRICS_METRICS_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `metrics`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_metrics_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_METRICS_METRICS_CLI_HPP
