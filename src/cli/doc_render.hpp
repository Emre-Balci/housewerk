/// @file doc_render.hpp
/// @brief The man page and the shell completions, written from the names, summaries and usages of the commands
///        (used by the generator docgen.cpp, which registers the same commands as `housewerk`).

#ifndef HOUSE_CLI_DOC_RENDER_HPP
#define HOUSE_CLI_DOC_RENDER_HPP

#include <string>
#include <string_view>
#include <vector>

#include "cli/usage_options.hpp"

namespace house::cli {

struct CommandDoc final {
    std::string name;
    std::string summary;
    std::string usage;
    UsageInfo info;  ///< parse_usage(usage)
};

struct DocSet final {
    std::string program{"housewerk"};
    std::string version;
    std::vector<CommandDoc> commands;  ///< in the order of registration
};

/// Makes the CommandDoc of one command.
[[nodiscard]] CommandDoc make_command_doc(std::string_view name, std::string_view summary, std::string_view usage);

/// @return text for roff's man macros: @p text with backslashes, hyphens and a leading dot or quote made literal.
[[nodiscard]] std::string roff_escape(std::string_view text);

[[nodiscard]] std::string render_man_page(const DocSet& docs);
[[nodiscard]] std::string render_bash_completion(const DocSet& docs);
[[nodiscard]] std::string render_zsh_completion(const DocSet& docs);
[[nodiscard]] std::string render_fish_completion(const DocSet& docs);

}  // namespace house::cli

#endif  // HOUSE_CLI_DOC_RENDER_HPP
