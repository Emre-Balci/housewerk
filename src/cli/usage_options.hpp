/// @file usage_options.hpp
/// @brief Reads a command's usage string ("[PATH] [--depth=N] [--notify=auto|log] [--all-users]") into the options,
///        the words and the kind of arguments it names, for the completions and the man page.

#ifndef HOUSE_CLI_USAGE_OPTIONS_HPP
#define HOUSE_CLI_USAGE_OPTIONS_HPP

#include <string>
#include <string_view>
#include <vector>

namespace house::cli {

struct UsageOption final {
    std::string name;                  ///< without the dashes: "depth"
    bool has_value{false};             ///< written `--name=VALUE`
    std::vector<std::string> choices;  ///< `--name=a|b|c`: the words of the value, when it is a list of words
    bool path{false};                  ///< the value is a file or folder (PATH, FILE, DIR, or an absolute path)
};

struct UsageInfo final {
    std::vector<UsageOption> options;  ///< in the order of the usage, each name once
    std::vector<std::string> words;    ///< lower case words that are not options: `show`, `set`, `remove`
    bool takes_path{false};            ///< a bare PATH, FILE or DIR argument
};

/// Reads @p usage. Text it does not know is ignored, so that any usage gives a result.
[[nodiscard]] UsageInfo parse_usage(std::string_view usage);

}  // namespace house::cli

#endif  // HOUSE_CLI_USAGE_OPTIONS_HPP
