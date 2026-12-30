/// @file paths.hpp
/// @brief Lexical operations on absolute Linux paths. Nothing here touches the file system.
///
/// Paths are byte strings, compared exactly (Linux file names are case-sensitive). A path with a ".." component is
/// refused, not resolved: resolving it lexically could step out of a folder through a symbolic link, and nothing in
/// Housewerk needs it.

#ifndef HOUSE_PLATFORM_PATHS_HPP
#define HOUSE_PLATFORM_PATHS_HPP

#include <string>
#include <string_view>

#include "platform/expected.hpp"

namespace house::platform {

/// @return @p path with repeated slashes, "." components and a trailing slash removed ("/" stays "/");
///         kInvalidArgument when it is empty, relative, contains a ".." component or a NUL byte.
[[nodiscard]] Expected<std::string> normalize_path(std::string_view path) noexcept;

/// @return true when @p path is @p root or lies below it. Both must be normalized; "/" contains every absolute path.
[[nodiscard]] bool is_inside(std::string_view path, std::string_view root) noexcept;

/// @return the folder @p path is in ("/a" for "/a/b", "/" for "/a"); empty for "/". @p path must be normalized.
[[nodiscard]] std::string_view parent_of(std::string_view path) noexcept;

/// @return the last component of @p path ("b" for "/a/b"); empty for "/". @p path must be normalized.
[[nodiscard]] std::string_view name_of(std::string_view path) noexcept;

/// @return @p folder and @p name joined with one slash. @p folder must be normalized; @p name is one component.
[[nodiscard]] std::string join_path(std::string_view folder, std::string_view name);

/// @return true when @p component contains a wildcard character of glob.hpp (`*`, `?` or `[`).
[[nodiscard]] bool has_wildcard(std::string_view component) noexcept;

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_PATHS_HPP
