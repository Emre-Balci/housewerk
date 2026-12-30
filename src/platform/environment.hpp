/// @file environment.hpp
/// @brief The folders and variables of one user, and expanding `~` and `$VARIABLES` in catalog paths.
///
/// Housewerk may clean for another account than its own (root cleaning a user's caches), so nothing here reads the
/// process's own environment implicitly: an environment is built for a user from explicit inputs, and only
/// process_variables() looks at this process's variables.

#ifndef HOUSE_PLATFORM_ENVIRONMENT_HPP
#define HOUSE_PLATFORM_ENVIRONMENT_HPP

#include <map>
#include <string>
#include <string_view>

#include "platform/expected.hpp"

namespace house::platform {

using Variables = std::map<std::string, std::string>;

/// One user's home and XDG base folders (XDG Base Directory specification), each normalized and absolute.
struct UserEnvironment final {
    std::string user;
    std::string home;
    std::string config_home;  ///< $XDG_CONFIG_HOME, default ~/.config
    std::string cache_home;   ///< $XDG_CACHE_HOME, default ~/.cache
    std::string data_home;    ///< $XDG_DATA_HOME, default ~/.local/share
    std::string state_home;   ///< $XDG_STATE_HOME, default ~/.local/state
    /// What `$NAME` expands to: the given variables, then USER, HOME and the four XDG folders as resolved here, then
    /// the user's folders from user-dirs.dirs (XDG_DOWNLOAD_DIR, XDG_DESKTOP_DIR...).
    Variables variables;
};

/// Builds the environment of @p user whose home is @p home. @p variables are that user's environment variables
/// (this process's for the user running it, empty for another account). An XDG variable that is unset, empty or
/// relative is ignored, as the specification says, and its default is used. @p user_dirs is the text of the user's
/// `user-dirs.dirs` (empty when there is none).
/// @return kInvalidArgument when @p home is not an absolute path without "..".
[[nodiscard]] Expected<UserEnvironment> make_user_environment(std::string_view user, std::string_view home,
                                                              const Variables& variables, std::string_view user_dirs);

/// Parses `user-dirs.dirs` (lines `XDG_NAME_DIR="$HOME/Folder"`, `#` comments). Values must be "$HOME/..." or
/// absolute; others are skipped, as xdg-user-dirs does.
/// @return the variables found, with $HOME replaced by @p home and normalized.
[[nodiscard]] Variables parse_user_dirs(std::string_view text, std::string_view home);

/// Reads `<config_home>/user-dirs.dirs` (at most 64 KiB). @return its text; empty when it is missing or unreadable.
[[nodiscard]] std::string read_user_dirs(std::string_view config_home);

/// @return this process's environment variables.
[[nodiscard]] Variables process_variables();

/// Expands a catalog path: a leading `~` (alone or before `/`) becomes the home, `$NAME` and `${NAME}` the variable
/// from @p environment. Wildcards are kept for glob.hpp. The result is normalized.
/// @return kNotFound when a variable is unset or empty (such a path finds nothing); kInvalidArgument for `~user`, a
///         `$` not followed by a name, an unterminated `${`, or a result that is not an absolute path without "..".
[[nodiscard]] Expected<std::string> expand_path(std::string_view pattern, const UserEnvironment& environment);

/// @return this machine's host name (uname), "unknown" when it cannot be read.
[[nodiscard]] std::string host_name();

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_ENVIRONMENT_HPP
