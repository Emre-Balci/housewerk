/// @file glob.hpp
/// @brief Finding the existing paths that a pattern with wildcards names.
///
/// A pattern is an absolute, normalized path (environment.hpp's expand_path makes one) whose components may hold
/// `*`, `?` and `[...]` (fnmatch syntax), or be `**` (zero or more folders).
/// - `*` and `?` do not match a leading dot: `.cache` needs a pattern starting with `.` (as in the shell).
/// - A folder reached through a wildcard is entered only if it is a real folder, not a symbolic link to one: a link
///   could lead anywhere, even outside the folder the item is about. A literal component may be a link
///   (`/home` -> `/var/home` on some systems): it is the path's own spelling.
/// - `**` descends only into real, not hidden folders on the file system of the folder where it starts, and at most
///   GlobLimits::max_depth deep (as the shell's globstar, it skips `.git` and the like).
/// - A match itself may be a symbolic link: it is returned as such (deleting it deletes the link).
/// Patterns cannot escape the wildcard characters; Housewerk's catalog has no such names.

#ifndef HOUSE_PLATFORM_GLOB_HPP
#define HOUSE_PLATFORM_GLOB_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/expected.hpp"

namespace house::platform {

struct GlobLimits final {
    std::uint32_t max_depth{8U};       ///< folders `**` may descend
    std::size_t max_matches{100000U};  ///< matches (and candidates at each step) before giving up
};

/// @return the existing paths that @p pattern names, sorted and each once; empty when nothing matches.
///         kInvalidArgument when @p pattern is not a normalized absolute path; kResourceLimit when the limits are
///         reached (the result would be incomplete, so none is given).
[[nodiscard]] Expected<std::vector<std::string>> expand_glob(std::string_view pattern, const GlobLimits& limits = {});

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_GLOB_HPP
