/// @file editor_cli.hpp
/// @brief `housewerk edit FILE [--read-only]`, and running the editor at this terminal for the TUI ("Edit
/// (Housewerk)").

#ifndef HOUSE_FEATURES_EDITOR_EDITOR_CLI_HPP
#define HOUSE_FEATURES_EDITOR_EDITOR_CLI_HPP

#include <string>

#include "cli/cli_context.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Registers `edit`. @p context must outlive the command line.
[[nodiscard]] takt::Status register_editor_commands(CliContext& context) noexcept;

/// Runs Housewerk's editor on @p path (absolute) at this terminal (stdin and stdout) until the person quits: opens it
/// (refusing links, anything but a regular file and files over editor::kMaxFileBytes; a binary file, a file this
/// process may not write, or @p read_only, opens read-only), and saves when asked. As root, the first save of a file
/// root owns asks once more. @p outcome: one sentence on how it ended, for the caller to show.
/// @return kOk; kInvalidArgument when there is no terminal; the opening error (kNotFound, kPermissionDenied,
///         kResourceLimit) with @p outcome saying why.
[[nodiscard]] takt::Status run_editor(const std::string& path, bool read_only, const CliContext& context,
                                      std::string& outcome);

}  // namespace house::cli

#endif  // HOUSE_FEATURES_EDITOR_EDITOR_CLI_HPP
