#include "core/guards/policy.hpp"

#include <utility>

#include "core/json_text.hpp"
#include "platform/expected.hpp"
#include "platform/paths.hpp"
#include "platform/trusted_file.hpp"
#include "takt/json/json_reader.hpp"

namespace house::core {

namespace {

[[nodiscard]] bool contains(const std::vector<Group>& groups, const Group group) noexcept {
    bool found{false};
    for (const Group candidate : groups) {
        if (candidate == group) {
            found = true;
            break;
        }
    }
    return found;
}

[[nodiscard]] takt::Status read_groups(takt::JsonReader& reader, std::vector<Group>& groups) {
    std::vector<std::string> names{};
    takt::Status status{read_json_string_list(reader, names, kAllGroups.size())};
    std::vector<Group> parsed{};
    for (const std::string& name : names) {
        if (!takt::is_ok(status)) {
            break;
        }
        Group group{Group::kSafe};
        status = parse_group(name, group);
        if (takt::is_ok(status) && !contains(parsed, group)) {
            parsed.push_back(group);
        }
    }
    if (takt::is_ok(status)) {
        groups = std::move(parsed);
    }
    return status;
}

[[nodiscard]] takt::Status check_paths(std::vector<std::string>& paths) {
    takt::Status status{takt::Status::kOk};
    for (std::string& path : paths) {
        const Expected<std::string> normalized{platform::normalize_path(path)};
        if (!normalized.has_value()) {
            status = takt::Status::kInvalidArgument;
            break;
        }
        path = normalized.value();
    }
    return status;
}

[[nodiscard]] takt::Status check_unattended(const Policy& policy) {
    takt::Status status{takt::Status::kOk};
    for (const Group group : policy.unattended_groups) {
        if ((group != Group::kSafe) && (group != Group::kDeveloper) && (group != Group::kPersonal)) {
            status = takt::Status::kInvalidArgument;
        }
    }
    for (const std::string& id : policy.unattended_items) {
        if (!is_valid_item_id(id)) {
            status = takt::Status::kInvalidArgument;
        }
    }
    return status;
}

}  // namespace

bool Policy::allows_group(const Group group) const noexcept {
    return contains(allowed_groups, group);
}

bool Policy::allows_unattended(const Item& item) const noexcept {
    bool allowed{allows_group(item.group) && (item.group != Group::kPackages) && group_is_cleanable(item.group)};
    if (allowed && !contains(unattended_groups, item.group)) {
        allowed = false;
        for (const std::string& id : unattended_items) {
            const bool has_instance{id.find('@') != std::string::npos};
            if ((id == item.id) || (!has_instance && (id == item_base_id(item.id)))) {
                allowed = true;
                break;
            }
        }
    }
    return allowed;
}

takt::Status parse_policy(const std::string_view json, Policy& policy) {
    Policy parsed{};
    std::uint32_t schema{Policy::kSchema};
    takt::JsonReader reader{json_span(json)};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (json_name_is(name, "schema")) {
            member = takt::read_unsigned32(reader, schema);
        } else if (json_name_is(name, "protected")) {
            member = read_json_string_list(reader, parsed.protected_paths, Policy::kMaxEntries);
        } else if (json_name_is(name, "allowed_groups")) {
            member = read_groups(reader, parsed.allowed_groups);
        } else if (json_name_is(name, "unattended_groups")) {
            member = read_groups(reader, parsed.unattended_groups);
        } else if (json_name_is(name, "unattended_items")) {
            member = read_json_string_list(reader, parsed.unattended_items, Policy::kMaxEntries);
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    if (takt::is_ok(status) && (schema > Policy::kSchema)) {
        status = takt::Status::kNotSupported;
    }
    if (takt::is_ok(status)) {
        status = check_paths(parsed.protected_paths);
    }
    if (takt::is_ok(status)) {
        status = check_unattended(parsed);
    }
    if (takt::is_ok(status)) {
        policy = std::move(parsed);
    }
    return status;
}

takt::Status read_policy(const platform::SystemRoots& roots, Policy& policy) {
    const Expected<std::string> text{
        platform::read_root_owned_file(roots.path("/etc/housewerk/policy.json"), Policy::kMaxFileBytes)};
    takt::Status status{text.status()};
    if (status == takt::Status::kNotFound) {
        policy = Policy{};
        status = takt::Status::kOk;
    } else if (takt::is_ok(status)) {
        status = parse_policy(text.value(), policy);
    } else {
        // The reader's error.
    }
    return status;
}

}  // namespace house::core
