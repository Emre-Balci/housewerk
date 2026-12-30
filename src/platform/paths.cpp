#include "platform/paths.hpp"

#include <algorithm>
#include <cstddef>

namespace house::platform {

Expected<std::string> normalize_path(const std::string_view path) noexcept {
    const bool valid_start{!path.empty() && (path.front() == '/') && (path.find('\0') == std::string_view::npos)};
    bool valid{valid_start};
    std::string normalized{};
    std::size_t index{0U};
    // Each pass consumes one component and the slashes before it, so the loop ends after at most path.size() passes.
    while (valid && (index < path.size())) {
        while ((index < path.size()) && (path[index] == '/')) {
            ++index;
        }
        const std::size_t end{std::min(path.find('/', index), path.size())};
        const std::string_view component{path.substr(index, end - index)};
        if (component == "..") {
            valid = false;
        } else if ((!component.empty()) && (component != ".")) {
            normalized += '/';
            normalized += component;
        } else {
            // An empty component (trailing slashes) or ".": nothing to add.
        }
        index = end;
    }
    Expected<std::string> result{Expected<std::string>::failure(takt::Status::kInvalidArgument)};
    if (valid) {
        if (normalized.empty()) {
            normalized = "/";
        }
        result = Expected<std::string>::success(std::move(normalized));
    }
    return result;
}

bool is_inside(const std::string_view path, const std::string_view root) noexcept {
    bool inside{false};
    if (root == "/") {
        inside = !path.empty() && (path.front() == '/');
    } else if (path.size() == root.size()) {
        inside = (path == root);
    } else {
        inside = (path.size() > root.size()) && (path.substr(0U, root.size()) == root) && (path[root.size()] == '/');
    }
    return inside;
}

std::string_view parent_of(const std::string_view path) noexcept {
    std::string_view parent{};
    if (path.size() > 1U) {
        const std::size_t slash{path.rfind('/')};
        parent = (slash == 0U) ? path.substr(0U, 1U) : path.substr(0U, slash);
    }
    return parent;
}

std::string_view name_of(const std::string_view path) noexcept {
    std::string_view name{};
    if (path.size() > 1U) {
        name = path.substr(path.rfind('/') + 1U);
    }
    return name;
}

std::string join_path(const std::string_view folder, const std::string_view name) {
    std::string joined{folder};
    if (joined.empty() || (joined.back() != '/')) {
        joined += '/';
    }
    joined += name;
    return joined;
}

bool has_wildcard(const std::string_view component) noexcept {
    return component.find_first_of("*?[") != std::string_view::npos;
}

}  // namespace house::platform
