/// @file store_support.hpp
/// @brief What `exclusions`, `custom-items` and `history` share: reading their few options, writing one of the user's
///        files, and opening one in an editor.

#ifndef HOUSE_CLI_STORE_SUPPORT_HPP
#define HOUSE_CLI_STORE_SUPPORT_HPP

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "cli/cli_context.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// What was given to a command with only a few options.
struct SimpleArguments final {
    bool json{false};
    bool has_last{false};
    std::string last_text;  ///< the value of --last=
    std::vector<std::string> positionals;
};

/// Which options and how many positional arguments a command accepts.
struct SimpleSpec final {
    bool json{false};
    bool last{false};
    std::size_t max_positionals{0U};
    std::size_t min_positionals{0U};
};

/// Reads @p tokens: `--json` and `--last=N` when @p spec allows them, positional arguments (everything after `--` is
/// one). Refused: any other option, a flag with a value, a repeated option, too few or too many positionals.
/// @return kOk; kInvalidArgument with a sentence in @p error.
[[nodiscard]] takt::Status parse_simple_arguments(takt::Span<const std::string_view> tokens, const SimpleSpec& spec,
                                                  SimpleArguments& arguments, std::string& error);

/// Writes @p content to the file @p file of the user's own set (mode 0600) or of the system's (@p system: mode 0644,
/// and a folder made for it is opened to everyone, since users read the system's files).
[[nodiscard]] takt::Status write_store_file(const std::string& file, std::string_view content, bool system);

/// Opens @p file in the user's editor ($VISUAL, $EDITOR, else nano or vi). Needs a terminal on stdin and stdout
/// (kInvalidArgument without). A missing file is made first with @p initial. As root, a file that someone else owns
/// is refused (kPermissionDenied). @p system tells whether @p file belongs to the system's set.
/// @return kOk; kInvalidArgument, kPermissionDenied, kNotFound (no editor), kSystemError (the editor failed).
[[nodiscard]] takt::Status edit_store_file(const CliContext& context, const std::string& file, std::string_view initial,
                                           bool system);

}  // namespace house::cli

#endif  // HOUSE_CLI_STORE_SUPPORT_HPP
