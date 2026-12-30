/// @file check_space_cli.hpp
/// @brief `housewerk check-space`, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_CHECK_SPACE_CHECK_SPACE_CLI_HPP
#define HOUSE_FEATURES_CHECK_SPACE_CHECK_SPACE_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `check-space`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_check_space_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_CHECK_SPACE_CHECK_SPACE_CLI_HPP
