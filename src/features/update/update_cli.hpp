/// @file update_cli.hpp
/// @brief `housewerk update-check`, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_UPDATE_UPDATE_CLI_HPP
#define HOUSE_FEATURES_UPDATE_UPDATE_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `update-check`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_update_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_UPDATE_UPDATE_CLI_HPP
