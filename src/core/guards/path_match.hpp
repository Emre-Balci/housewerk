/// @file path_match.hpp
/// @brief Matching normalized paths component by component, with fnmatch patterns in components (internal to guards).

#ifndef HOUSE_CORE_GUARDS_PATH_MATCH_HPP
#define HOUSE_CORE_GUARDS_PATH_MATCH_HPP

#include <cstddef>
#include <string_view>
#include <vector>

namespace house::core::guards_detail {

/// The most components a path may have here; deeper paths never match a pattern (patterns are shorter).
inline constexpr std::size_t kMaxComponents{512U};

/// @return the components of the normalized absolute @p path ("/" has none), as views into it.
[[nodiscard]] std::vector<std::string_view> split_components(std::string_view path);

/// @return true when @p component matches @p pattern: fnmatch without flags when the pattern has a wildcard (so `*`
///         matches hidden names), byte equality otherwise.
[[nodiscard]] bool component_matches(std::string_view pattern, std::string_view component);

/// @return true when the first pattern.size() components of @p path match @p pattern's: @p path is the pattern's
///         path or below it.
[[nodiscard]] bool at_or_below(const std::vector<std::string_view>& pattern, const std::vector<std::string_view>& path);

/// @return true when @p path is strictly above a path the pattern matches: it is shorter and each of its components
///         matches the pattern's at the same place.
[[nodiscard]] bool strictly_above(const std::vector<std::string_view>& pattern,
                                  const std::vector<std::string_view>& path);

}  // namespace house::core::guards_detail

#endif  // HOUSE_CORE_GUARDS_PATH_MATCH_HPP
