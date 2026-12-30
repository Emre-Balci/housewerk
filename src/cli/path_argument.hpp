/// @file path_argument.hpp
/// @brief The PATH argument of the commands that look at a folder (explore, list-all).

#ifndef HOUSE_CLI_PATH_ARGUMENT_HPP
#define HOUSE_CLI_PATH_ARGUMENT_HPP

#include <string>

namespace house::cli {

/// @return @p text as an absolute, normalized, real path (a relative one is taken from the current folder), or empty
///         when it cannot be made one.
[[nodiscard]] std::string absolute_path_argument(const std::string& text);

/// @return the folder looked at without a PATH: "/" for root, the home folder for a user.
[[nodiscard]] std::string default_folder_argument();

}  // namespace house::cli

#endif  // HOUSE_CLI_PATH_ARGUMENT_HPP
