/// @file serve_command.hpp
/// @brief `housewerk serve --stdio [--user=U,.. | --all-users] [--custom-items=FILE]`: the engine for a window in
///        another process (server/serve.hpp), started as `pkexec housewerk serve --stdio` or over ssh.

#ifndef HOUSE_CLI_SERVE_COMMAND_HPP
#define HOUSE_CLI_SERVE_COMMAND_HPP

#include "cli/cli_context.hpp"

namespace house::cli {

[[nodiscard]] takt::Status add_serve_command(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_SERVE_COMMAND_HPP
