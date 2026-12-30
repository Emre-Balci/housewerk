#include "core/guards/exclusions.hpp"

#include <utility>

#include "core/guards/path_match.hpp"
#include "core/model/item.hpp"
#include "core/text.hpp"
#include "platform/expected.hpp"
#include "platform/paths.hpp"

namespace house::core {

namespace {

constexpr std::string_view kByteOrderMark{"\xEF\xBB\xBF"};
constexpr std::string_view kItemPrefix{"item:"};

[[nodiscard]] std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t') || (text.front() == '\r'))) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && ((text.back() == ' ') || (text.back() == '\t') || (text.back() == '\r'))) {
        text.remove_suffix(1U);
    }
    return text;
}

[[nodiscard]] bool starts_with_item_prefix(const std::string_view text) noexcept {
    bool matches{text.size() >= kItemPrefix.size()};
    for (std::size_t index{0U}; matches && (index < kItemPrefix.size()); ++index) {
        char character{text[index]};
        if ((character >= 'A') && (character <= 'Z')) {
            character = static_cast<char>(character - 'A' + 'a');
        }
        matches = character == kItemPrefix[index];
    }
    return matches;
}

[[nodiscard]] bool has_double_star(const std::string_view path) {
    bool found{false};
    for (const std::string_view component : guards_detail::split_components(path)) {
        if (component == "**") {
            found = true;
            break;
        }
    }
    return found;
}

}  // namespace

Exclusions Exclusions::parse(std::string_view text, const platform::UserEnvironment& environment) {
    Exclusions exclusions{};
    if ((text.size() >= kByteOrderMark.size()) && (text.substr(0U, kByteOrderMark.size()) == kByteOrderMark)) {
        text.remove_prefix(kByteOrderMark.size());
    }
    std::uint32_t number{0U};
    bool full{false};
    // Each pass consumes one line of the text.
    while (!text.empty()) {
        const std::size_t end{text.find('\n')};
        const std::string_view raw{text.substr(0U, end)};
        text.remove_prefix((end == std::string_view::npos) ? text.size() : (end + 1U));
        ++number;
        const std::string_view line{trim(raw)};
        if (line.empty() || (line.front() == '#')) {
            continue;
        }
        if ((exclusions.paths_.size() + exclusions.items_.size()) >= kMaxEntries) {
            if (!full) {
                exclusions.ignored_.push_back(
                    IgnoredLine{number, std::string{line}, std::string{tr("too many entries")}});
                full = true;
            }
            continue;
        }
        if (starts_with_item_prefix(line)) {
            const std::string_view id{trim(line.substr(kItemPrefix.size()))};
            if (!exclusions.add_item(id)) {
                exclusions.ignored_.push_back(
                    IgnoredLine{number, std::string{line}, std::string{tr("not a valid item id")}});
            }
            continue;
        }
        const Expected<std::string> expanded{platform::expand_path(line, environment)};
        if (!expanded.has_value()) {
            exclusions.ignored_.push_back(IgnoredLine{
                number, std::string{line}, std::string{tr("not an absolute path, or a variable is not set")}});
        } else if (!exclusions.add_path(expanded.value())) {
            exclusions.ignored_.push_back(
                IgnoredLine{number, std::string{line},
                            std::string{tr("not a usable path: a .. or ** component, or the root folder")}});
        } else {
            // Added.
        }
    }
    return exclusions;
}

bool Exclusions::add_path(const std::string_view pattern) {
    const Expected<std::string> normalized{platform::normalize_path(pattern)};
    // "/" would exclude everything, which is surely a mistake: refused like other unusable entries.
    const bool usable{normalized.has_value() && (normalized.value() != "/") && !has_double_star(normalized.value())};
    if (usable) {
        paths_.push_back(normalized.value());
    }
    return usable;
}

bool Exclusions::add_item(const std::string_view id) {
    const bool valid{is_valid_item_id(id)};
    if (valid) {
        items_.emplace_back(id);
    }
    return valid;
}

bool Exclusions::excludes_path(const std::string_view path) const {
    const std::vector<std::string_view> components{guards_detail::split_components(path)};
    bool excluded{false};
    for (const std::string& pattern : paths_) {
        if (guards_detail::at_or_below(guards_detail::split_components(pattern), components)) {
            excluded = true;
            break;
        }
    }
    return excluded;
}

bool Exclusions::contains_excluded(const std::string_view path) const {
    const std::vector<std::string_view> components{guards_detail::split_components(path)};
    bool contains{false};
    for (const std::string& pattern : paths_) {
        if (guards_detail::strictly_above(guards_detail::split_components(pattern), components)) {
            contains = true;
            break;
        }
    }
    return contains;
}

bool Exclusions::excludes_item(const std::string_view id) const noexcept {
    bool excluded{false};
    for (const std::string& entry : items_) {
        const bool has_instance{entry.find('@') != std::string::npos};
        if ((entry == id) || (!has_instance && (entry == item_base_id(id)))) {
            excluded = true;
            break;
        }
    }
    return excluded;
}

}  // namespace house::core
