/// @file explorer_cli.hpp
/// @brief `housewerk explore`, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_EXPLORER_EXPLORER_CLI_HPP
#define HOUSE_FEATURES_EXPLORER_EXPLORER_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `explore`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_explorer_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_EXPLORER_EXPLORER_CLI_HPP
