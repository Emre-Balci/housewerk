/// @file all_commands.hpp
/// @brief The list of commands of the command line: registered by `housewerk` and by the generator of the man page and
///        the completions (docgen.cpp), so that they cannot differ.

#ifndef HOUSE_CLI_ALL_COMMANDS_HPP
#define HOUSE_CLI_ALL_COMMANDS_HPP

#include <string_view>

#include "cli/cli_context.hpp"

namespace house::cli {

/// Registers every command of this program into @p context.commands: `version`, the cleaner, the stores and the
/// commands of every feature the program was built with. Registering only records names, texts and handlers: it reads
/// no file and runs nothing. @p program_name must outlive the registry (a string literal); `version` prints it.
/// @return kOk, or the registry's error (a duplicate name, too many commands: a bug in this program).
[[nodiscard]] takt::Status register_all_commands(CliContext& context, std::string_view program_name) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_ALL_COMMANDS_HPP
