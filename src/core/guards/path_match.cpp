#include "core/guards/path_match.hpp"

#include <fnmatch.h>

#include <string>

#include "platform/paths.hpp"

namespace house::core::guards_detail {

std::vector<std::string_view> split_components(const std::string_view path) {
    std::vector<std::string_view> components{};
    std::size_t start{1U};
    // Each pass consumes one component; a normalized path of n bytes has fewer than n components.
    while ((start < path.size()) && (components.size() < kMaxComponents)) {
        std::size_t end{path.find('/', start)};
        if (end == std::string_view::npos) {
            end = path.size();
        }
        components.push_back(path.substr(start, end - start));
        start = end + 1U;
    }
    return components;
}

bool component_matches(const std::string_view pattern, const std::string_view component) {
    bool matches{false};
    if (platform::has_wildcard(pattern)) {
        const std::string pattern_text{pattern};
        const std::string component_text{component};
        matches = ::fnmatch(pattern_text.c_str(), component_text.c_str(), 0) == 0;
    } else {
        matches = pattern == component;
    }
    return matches;
}

bool at_or_below(const std::vector<std::string_view>& pattern, const std::vector<std::string_view>& path) {
    bool matches{path.size() >= pattern.size()};
    for (std::size_t index{0U}; matches && (index < pattern.size()); ++index) {
        matches = component_matches(pattern[index], path[index]);
    }
    return matches;
}

bool strictly_above(const std::vector<std::string_view>& pattern, const std::vector<std::string_view>& path) {
    bool matches{path.size() < pattern.size()};
    for (std::size_t index{0U}; matches && (index < path.size()); ++index) {
        matches = component_matches(pattern[index], path[index]);
    }
    return matches;
}

}  // namespace house::core::guards_detail
