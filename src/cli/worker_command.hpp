/// @file worker_command.hpp
/// @brief `housewerk worker --stdio`: the per-user worker (server/worker.hpp), started by Housewerk itself as root.

#ifndef HOUSE_CLI_WORKER_COMMAND_HPP
#define HOUSE_CLI_WORKER_COMMAND_HPP

#include "cli/cli_context.hpp"

namespace house::cli {

[[nodiscard]] takt::Status add_worker_command(CliContext& context) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_WORKER_COMMAND_HPP
