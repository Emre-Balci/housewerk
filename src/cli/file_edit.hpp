/// @file file_edit.hpp
/// @brief Changing the user's own text files (exclusions, custom items) from the command line: adding a line, and
///        choosing the editor. The pure parts are here; the commands do the file work.

#ifndef HOUSE_CLI_FILE_EDIT_HPP
#define HOUSE_CLI_FILE_EDIT_HPP

#include <string>
#include <string_view>
#include <vector>

namespace house::cli {

/// @return @p existing with @p line added as a last line, as DiskCleaner does: earlier lines are kept as they are, a
///         file that lacks a final newline gets one first, and the result ends in a newline.
[[nodiscard]] std::string append_line(std::string_view existing, std::string_view line);

/// @return true when @p content has a line that is @p line once spaces around both and a CR at the end are dropped.
[[nodiscard]] bool has_line(std::string_view content, std::string_view line);

/// @return the editor to start from the values of $VISUAL and $EDITOR: the first that is not blank, as it is written
///         (it may hold arguments, "code -w"); empty when both are blank. The fallback (nano, vi) is the command's.
[[nodiscard]] std::string choose_editor(std::string_view visual, std::string_view editor);

/// Splits an editor setting at spaces and tabs into program and arguments. There is no quoting: a program whose path
/// holds a space cannot be named in $EDITOR, as with many tools.
[[nodiscard]] std::vector<std::string> split_command(std::string_view text);

}  // namespace house::cli

#endif  // HOUSE_CLI_FILE_EDIT_HPP
