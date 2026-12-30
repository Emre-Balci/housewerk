#include "core/model/item.hpp"

#include <cstddef>
#include <utility>

namespace house::core {

namespace {

constexpr std::size_t kMaxHandlerIdLength{64U};
constexpr std::size_t kMaxTagLength{64U};

[[nodiscard]] bool is_lower_or_digit(const char character) noexcept {
    return ((character >= 'a') && (character <= 'z')) || ((character >= '0') && (character <= '9'));
}

[[nodiscard]] bool is_valid_base(const std::string_view base) noexcept {
    bool valid{!base.empty() && is_lower_or_digit(base.front()) && (base.back() != '.')};
    char previous{'\0'};
    for (const char character : base) {
        if (!valid) {
            break;
        }
        const bool allowed{is_lower_or_digit(character) || (character == '.') || (character == '-') ||
                           (character == '_')};
        valid = allowed && ((character != '.') || (previous != '.'));
        previous = character;
    }
    return valid;
}

[[nodiscard]] bool is_valid_instance(const std::string_view instance) noexcept {
    bool valid{!instance.empty()};
    for (const char character : instance) {
        // Printable ASCII without the space, and no second '@'. Bytes of UTF-8 names (>= 0x80) are allowed.
        const auto byte{static_cast<unsigned char>(character)};
        if ((byte <= 0x20U) || (byte == 0x7FU) || (character == '@')) {
            valid = false;
            break;
        }
    }
    return valid;
}

[[nodiscard]] bool is_valid_tag(const std::string_view tag) noexcept {
    bool valid{!tag.empty() && (tag.size() <= kMaxTagLength)};
    for (const char character : tag) {
        if (!is_lower_or_digit(character) && (character != '-')) {
            valid = false;
            break;
        }
    }
    return valid;
}

}  // namespace

std::string_view group_name(const Group group) noexcept {
    std::string_view name{"safe"};
    switch (group) {
        case Group::kSafe:
            name = "safe";
            break;
        case Group::kDeveloper:
            name = "developer";
            break;
        case Group::kPersonal:
            name = "personal";
            break;
        case Group::kSystem:
            name = "system";
            break;
        case Group::kPackages:
            name = "packages";
            break;
        case Group::kHidden:
            name = "hidden";
            break;
        case Group::kReference:
            name = "reference";
            break;
    }
    return name;
}

takt::Status parse_group(const std::string_view name, Group& group) noexcept {
    takt::Status status{takt::Status::kInvalidArgument};
    for (const Group candidate : kAllGroups) {
        if (group_name(candidate) == name) {
            group = candidate;
            status = takt::Status::kOk;
            break;
        }
    }
    return status;
}

bool group_needs_root(const Group group) noexcept {
    return (group == Group::kSystem) || (group == Group::kHidden);
}

bool group_is_cleanable(const Group group) noexcept {
    return group != Group::kReference;
}

std::string_view scope_name(const Scope scope) noexcept {
    return (scope == Scope::kSystem) ? std::string_view{"system"} : std::string_view{"user"};
}

Scope default_scope(const Group group) noexcept {
    return (group_needs_root(group) || (group == Group::kReference)) ? Scope::kSystem : Scope::kUser;
}

takt::Status parse_scope(const std::string_view name, Scope& scope) noexcept {
    takt::Status status{takt::Status::kOk};
    if (name == "user") {
        scope = Scope::kUser;
    } else if (name == "system") {
        scope = Scope::kSystem;
    } else {
        status = takt::Status::kInvalidArgument;
    }
    return status;
}

void Parameters::set(std::string key, std::string value) {
    std::vector<std::string> values{};
    values.push_back(std::move(value));
    values_[std::move(key)] = std::move(values);
}

void Parameters::set_list(std::string key, std::vector<std::string> values) {
    values_[std::move(key)] = std::move(values);
}

bool Parameters::has(const std::string_view key) const noexcept {
    return values_.find(key) != values_.end();
}

const std::string* Parameters::text(const std::string_view key) const noexcept {
    const std::string* value{nullptr};
    const auto found{values_.find(key)};
    if ((found != values_.end()) && (found->second.size() == 1U)) {
        value = &found->second.front();
    }
    return value;
}

const std::vector<std::string>* Parameters::list(const std::string_view key) const noexcept {
    const std::vector<std::string>* values{nullptr};
    const auto found{values_.find(key)};
    if (found != values_.end()) {
        values = &found->second;
    }
    return values;
}

bool Item::has_tag(const std::string_view tag) const noexcept {
    bool found{false};
    for (const std::string& candidate : tags) {
        if (candidate == tag) {
            found = true;
            break;
        }
    }
    return found;
}

bool is_valid_item_id(const std::string_view id) noexcept {
    bool valid{!id.empty() && (id.size() <= kMaxItemIdLength)};
    if (valid) {
        const std::size_t at{id.find('@')};
        if (at == std::string_view::npos) {
            valid = is_valid_base(id);
        } else {
            valid = is_valid_base(id.substr(0U, at)) && is_valid_instance(id.substr(at + 1U));
        }
    }
    return valid;
}

std::string_view item_base_id(const std::string_view id) noexcept {
    return id.substr(0U, id.find('@'));
}

bool is_valid_handler_id(const std::string_view id) noexcept {
    bool valid{!id.empty() && (id.size() <= kMaxHandlerIdLength) && (id.front() >= 'a') && (id.front() <= 'z')};
    for (const char character : id) {
        if (!is_lower_or_digit(character) && (character != '-')) {
            valid = false;
            break;
        }
    }
    return valid;
}

takt::Status check_item_shape(const Item& item) noexcept {
    bool valid{is_valid_item_id(item.id) && !item.name.empty() && is_valid_handler_id(item.action.id) &&
               is_valid_handler_id(item.probe.id)};
    if (valid) {
        // Reference items are measured, never cleaned: they have no action, and only they have none.
        valid = (item.group == Group::kReference) == (item.action.id == kNoAction);
    }
    if (valid) {
        for (const std::string& tag : item.tags) {
            if (!is_valid_tag(tag)) {
                valid = false;
                break;
            }
        }
    }
    if (valid && item.has_owner) {
        valid = !item.owner.user.empty() && !item.owner.home.empty() && (item.owner.home.front() == '/');
    }
    return valid ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

}  // namespace house::core
