/// @file network_cli.hpp
/// @brief `housewerk network`, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_NETWORK_NETWORK_CLI_HPP
#define HOUSE_FEATURES_NETWORK_NETWORK_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `network`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_network_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_NETWORK_NETWORK_CLI_HPP
