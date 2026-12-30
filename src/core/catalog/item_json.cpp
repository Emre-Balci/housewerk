#include "core/catalog/item_json.hpp"

#include <utility>

#include "core/json_text.hpp"
#include "core/text.hpp"
#include "takt/json/json_reader.hpp"

namespace house::core {

namespace {

constexpr std::size_t kMaxListEntries{1000U};

/// Reads a handler: "id", or {"id": "...", "name": "value", "list": ["a", "b"]}.
[[nodiscard]] takt::Status read_handler(takt::JsonReader& reader, HandlerRef& handler) {
    takt::Status status{takt::Status::kOk};
    if (reader.peek() == takt::JsonType::kString) {
        status = read_json_string(reader, handler.id);
    } else {
        HandlerRef read{};
        status = takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
            takt::Status member{takt::Status::kOk};
            const std::string key{name.data(), name.size()};
            if (key == "id") {
                member = read_json_string(reader, read.id);
            } else if (reader.peek() == takt::JsonType::kString) {
                std::string value{};
                member = read_json_string(reader, value);
                read.parameters.set(key, std::move(value));
            } else {
                std::vector<std::string> values{};
                member = read_json_string_list(reader, values, kMaxListEntries);
                read.parameters.set_list(key, std::move(values));
            }
            return member;
        });
        if (takt::is_ok(status)) {
            handler = std::move(read);
        }
    }
    return status;
}

/// Reads a group name. An unknown name is the item's problem, not the file's: @p problem says so.
[[nodiscard]] takt::Status read_group(takt::JsonReader& reader, Group& group, std::string& problem) {
    std::string name{};
    const takt::Status status{read_json_string(reader, name)};
    if (takt::is_ok(status) && !takt::is_ok(parse_group(name, group))) {
        problem = fill(tr("unknown group \"{0}\""), {name});
    }
    return status;
}

[[nodiscard]] takt::Status read_scope(takt::JsonReader& reader, Scope& scope, std::string& problem) {
    std::string name{};
    const takt::Status status{read_json_string(reader, name)};
    if (takt::is_ok(status) && !takt::is_ok(parse_scope(name, scope))) {
        problem = fill(tr("unknown scope \"{0}\""), {name});
    }
    return status;
}

/// The members of one item that are true or false.
[[nodiscard]] bool* flag_of(Item& item, const std::string_view name) noexcept {
    bool* flag{nullptr};  // NOLINT(misc-const-correctness): the caller writes to it
    if (name == "checked_by_default") {
        flag = &item.checked_by_default;
    } else if (name == "recyclable") {
        flag = &item.recyclable;
    } else if (name == "count_in_total") {
        flag = &item.count_in_total;
    } else if (name == "needs_restart_check") {
        flag = &item.needs_restart_check;
    } else {
        // Not a flag.
    }
    return flag;
}

/// The members of one item that are lists of strings.
[[nodiscard]] std::vector<std::string>* list_of(Item& item, const std::string_view name) noexcept {
    std::vector<std::string>* list{nullptr};  // NOLINT(misc-const-correctness): the caller writes to it
    if (name == "tags") {
        list = &item.tags;
    } else if (name == "paths") {
        list = &item.paths;
    } else if (name == "guard_process") {
        list = &item.guard_process;
    } else {
        // Not a list.
    }
    return list;
}

/// The members of one item that are strings.
[[nodiscard]] std::string* text_of(Item& item, const std::string_view name) noexcept {
    std::string* text{nullptr};  // NOLINT(misc-const-correctness): the caller writes to it
    if (name == "id") {
        text = &item.id;
    } else if (name == "name") {
        text = &item.name;
    } else if (name == "description") {
        text = &item.description;
    } else {
        // Not a string.
    }
    return text;
}

struct ItemFields final {
    std::string problem;
    bool has_group{false};
    bool has_scope{false};
    bool has_action{false};
    bool has_probe{false};
};

[[nodiscard]] takt::Status read_member(takt::JsonReader& reader, const std::string_view name, Item& item,
                                       ItemFields& fields) {
    takt::Status status{takt::Status::kOk};
    if (std::string* const text{text_of(item, name)}; text != nullptr) {
        status = read_json_string(reader, *text);
    } else if (std::vector<std::string>* const list{list_of(item, name)}; list != nullptr) {
        status = read_json_string_list(reader, *list, kMaxListEntries);
    } else if (bool* const flag{flag_of(item, name)}; flag != nullptr) {
        status = reader.read_bool(*flag);
    } else if (name == "group") {
        status = read_group(reader, item.group, fields.problem);
        fields.has_group = true;
    } else if (name == "scope") {
        status = read_scope(reader, item.scope, fields.problem);
        fields.has_scope = true;
    } else if (name == "action") {
        status = read_handler(reader, item.action);
        fields.has_action = true;
    } else if (name == "probe") {
        status = read_handler(reader, item.probe);
        fields.has_probe = true;
    } else if (name == "min_age_days") {
        status = takt::read_unsigned32(reader, item.min_age_days);
    } else if (name == "keep_newest") {
        status = takt::read_unsigned32(reader, item.keep_newest);
    } else {
        status = reader.skip_value();
    }
    return status;
}

/// Reads one item. @return the reader's status: anything but kOk means the JSON is broken. A JSON-correct item that
///         is not a usable item (an unknown group, a required member missing) leaves @p problem set.
[[nodiscard]] takt::Status read_item(takt::JsonReader& reader, Item& item, std::string& problem) {
    ItemFields fields{};
    const takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        return read_member(reader, std::string_view{name.data(), name.size()}, item, fields);
    })};
    if (takt::is_ok(status)) {
        if (!fields.problem.empty()) {
            problem = std::move(fields.problem);
        } else if (item.id.empty() || item.name.empty() || !fields.has_group) {
            problem = std::string{tr("the members id, name and group are required")};
        } else {
            if (!fields.has_scope) {
                item.scope = default_scope(item.group);
            }
            if (!fields.has_probe) {
                item.probe.id = "size";
            }
            if (!fields.has_action && (item.group == Group::kReference)) {
                item.action.id = kNoAction;
            }
        }
    }
    return status;
}

/// Reads the "items" array: usable items go to @p read, unusable ones to @p problems.
/// @return the reader's status (anything but kOk refuses the file), or kResourceLimit above kMaxItemsPerFile.
[[nodiscard]] takt::Status read_items_array(takt::JsonReader& reader, const std::string_view source,
                                            std::vector<Item>& read, std::vector<LoadIssue>& problems) {
    return takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        if (index >= kMaxItemsPerFile) {
            return takt::Status::kResourceLimit;
        }
        Item item{};
        std::string problem{};
        // Broken JSON (or a value of the wrong type) refuses the file; an unusable item only itself.
        const takt::Status element{read_item(reader, item, problem)};
        if (takt::is_ok(element) && problem.empty()) {
            read.push_back(std::move(item));
        } else if (takt::is_ok(element)) {
            problems.push_back(LoadIssue{std::string{source}, item.id, problem});
        } else {
            // The file is refused by the caller.
        }
        return element;
    });
}

}  // namespace

takt::Status parse_items(const std::string_view json, const std::string_view source, std::vector<Item>& items,
                         std::vector<LoadIssue>& issues) {
    std::vector<Item> read{};
    std::vector<LoadIssue> problems{};
    std::uint32_t schema{kItemSchema};
    bool has_items{false};
    takt::JsonReader reader{json_span(json)};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (json_name_is(name, "schema")) {
            member = takt::read_unsigned32(reader, schema);
        } else if (json_name_is(name, "items")) {
            has_items = true;
            member = read_items_array(reader, source, read, problems);
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    if (takt::is_ok(status) && !has_items) {
        status = takt::Status::kInvalidArgument;
    }
    if (takt::is_ok(status) && (schema > kItemSchema)) {
        status = takt::Status::kNotSupported;
    }
    if (takt::is_ok(status)) {
        for (Item& item : read) {
            items.push_back(std::move(item));
        }
        for (LoadIssue& issue : problems) {
            issues.push_back(std::move(issue));
        }
    } else {
        issues.push_back(LoadIssue{std::string{source}, std::string{},
                                   (status == takt::Status::kNotSupported)
                                       ? std::string{"made for a newer version of Housewerk (schema)"}
                                       : std::string{"not a valid catalog file (broken JSON or a wrong value type)"}});
    }
    return status;
}

}  // namespace house::core
