/// @file memory_cli.hpp
/// @brief `housewerk memory` and `housewerk free-memory`, registered by the generated feature registration
///        (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_MEMORY_MEMORY_CLI_HPP
#define HOUSE_FEATURES_MEMORY_MEMORY_CLI_HPP

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `memory` and `free-memory`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_memory_commands(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_FEATURES_MEMORY_MEMORY_CLI_HPP
