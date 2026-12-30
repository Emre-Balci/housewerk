#include "server/client.hpp"

#include <functional>
#include <limits>
#include <utility>

#include "core/json_text.hpp"
#include "server/json_parts.hpp"
#include "takt/json/json_reader.hpp"
#include "takt/json/json_writer.hpp"

namespace house::server {

namespace {

/// Reads an unsigned number into @p value's own type, refusing one it cannot hold. A template so the cast is not
/// "useless" where the type is std::uint64_t itself (std::size_t on 64-bit systems; GCC 9 flags that cast).
template <typename Unsigned>
[[nodiscard]] takt::Status read_unsigned_as(takt::JsonReader& reader, Unsigned& value) noexcept {
    std::uint64_t wide{0U};
    const takt::Status status{takt::read_unsigned(reader, wide)};
    if (!takt::is_ok(status)) {
        return status;
    }
    if (wide > std::numeric_limits<Unsigned>::max()) {
        return takt::Status::kInvalidArgument;
    }
    value = static_cast<Unsigned>(wide);
    return takt::Status::kOk;
}

constexpr std::size_t kMaxItems{100000U};
constexpr std::size_t kMaxListEntries{10000U};
constexpr std::size_t kMaxSkipped{100000U};

[[nodiscard]] takt::Status read_item_info(takt::JsonReader& reader, core::Item& item) {
    std::string group{};
    std::string scope{};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "id")) {
            member = core::read_json_string(reader, item.id);
        } else if (core::json_name_is(name, "name")) {
            member = core::read_json_string(reader, item.name);
        } else if (core::json_name_is(name, "description")) {
            member = core::read_json_string(reader, item.description);
        } else if (core::json_name_is(name, "group")) {
            member = core::read_json_string(reader, group);
        } else if (core::json_name_is(name, "scope")) {
            member = core::read_json_string(reader, scope);
        } else if (core::json_name_is(name, "tags")) {
            member = core::read_json_string_list(reader, item.tags, kMaxListEntries);
        } else if (core::json_name_is(name, "paths")) {
            member = core::read_json_string_list(reader, item.paths, kMaxListEntries);
        } else if (core::json_name_is(name, "checked_by_default")) {
            member = reader.read_bool(item.checked_by_default);
        } else if (core::json_name_is(name, "count_in_total")) {
            member = reader.read_bool(item.count_in_total);
        } else if (core::json_name_is(name, "recyclable")) {
            member = reader.read_bool(item.recyclable);
        } else if (core::json_name_is(name, "needs_restart_check")) {
            member = reader.read_bool(item.needs_restart_check);
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status)) {
        status = core::parse_group(group, item.group);
    }
    if (takt::is_ok(status)) {
        status = core::parse_scope(scope, item.scope);
    }
    return status;
}

[[nodiscard]] takt::Status read_items(takt::JsonReader& reader, std::vector<core::Item>& items) {
    return takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        core::Item item{};
        const takt::Status element{(index < kMaxItems) ? read_item_info(reader, item) : takt::Status::kResourceLimit};
        if (takt::is_ok(element)) {
            items.push_back(std::move(item));
        }
        return element;
    });
}

/// A scanned item (write_scan_item's shape): only its measurement is kept.
[[nodiscard]] takt::Status read_measurement(takt::JsonReader& reader, core::Measurement& measurement) {
    std::string state{};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "state")) {
            member = core::read_json_string(reader, state);
        } else if (core::json_name_is(name, "bytes")) {
            member = takt::read_unsigned(reader, measurement.bytes);
        } else if (core::json_name_is(name, "files")) {
            member = takt::read_unsigned(reader, measurement.files);
        } else if (core::json_name_is(name, "upper_bound")) {
            member = reader.read_bool(measurement.upper_bound);
        } else if (core::json_name_is(name, "note")) {
            member = core::read_json_string(reader, measurement.note);
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status) && !core::parse_measure_state(state, measurement.state)) {
        status = takt::Status::kInvalidArgument;
    }
    return status;
}

[[nodiscard]] takt::Status read_skipped(takt::JsonReader& reader, std::vector<core::Skipped>& list) {
    return takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        if (index >= kMaxSkipped) {
            return takt::Status::kResourceLimit;
        }
        core::Skipped skipped{};
        std::string reason{};
        takt::Status element{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
            takt::Status member{takt::Status::kOk};
            if (core::json_name_is(name, "path")) {
                member = core::read_json_string(reader, skipped.path);
            } else if (core::json_name_is(name, "reason")) {
                member = core::read_json_string(reader, reason);
            } else if (core::json_name_is(name, "detail")) {
                member = core::read_json_string(reader, skipped.detail);
            } else {
                member = reader.skip_value();
            }
            return member;
        })};
        if (takt::is_ok(element) && !core::parse_skip_reason(reason, skipped.reason)) {
            element = takt::Status::kInvalidArgument;
        }
        if (takt::is_ok(element)) {
            list.push_back(std::move(skipped));
        }
        return element;
    });
}

[[nodiscard]] takt::Status read_item_plan(takt::JsonReader& reader, core::ItemPlan& plan) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "id")) {
            member = core::read_json_string(reader, plan.item_id);
        } else if (core::json_name_is(name, "estimated_bytes")) {
            member = takt::read_unsigned(reader, plan.estimated_bytes);
        } else if (core::json_name_is(name, "roots")) {
            member = read_roots(reader, plan.roots);
        } else if (core::json_name_is(name, "commands")) {
            member = read_commands(reader, plan.commands);
        } else if (core::json_name_is(name, "edits")) {
            member = read_edits(reader, plan.edits);
        } else if (core::json_name_is(name, "skipped")) {
            member = read_skipped(reader, plan.skipped);
        } else {
            member = reader.skip_value();
        }
        return member;
    });
}

[[nodiscard]] takt::Status read_plan(takt::JsonReader& reader, core::Plan& plan) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "id")) {
            member = core::read_json_string(reader, plan.id);
        } else if (core::json_name_is(name, "created")) {
            member = takt::read_signed(reader, plan.created_unix);
        } else if (core::json_name_is(name, "expires")) {
            member = takt::read_signed(reader, plan.expires_unix);
        } else if (core::json_name_is(name, "dry_run")) {
            member = reader.read_bool(plan.dry_run);
        } else if (core::json_name_is(name, "items")) {
            member = takt::for_each_element(reader, [&](const std::size_t index) noexcept {
                core::ItemPlan item{};
                const takt::Status element{(index < kMaxItems) ? read_item_plan(reader, item)
                                                               : takt::Status::kResourceLimit};
                if (takt::is_ok(element)) {
                    plan.items.push_back(std::move(item));
                }
                return element;
            });
        } else {
            member = reader.skip_value();
        }
        return member;
    });
}

[[nodiscard]] takt::Status read_item_result(takt::JsonReader& reader, core::ItemResult& result) {
    std::string outcome{};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "id")) {
            member = core::read_json_string(reader, result.item_id);
        } else if (core::json_name_is(name, "outcome")) {
            member = core::read_json_string(reader, outcome);
        } else if (core::json_name_is(name, "removed_bytes")) {
            member = takt::read_unsigned(reader, result.removed_bytes);
        } else if (core::json_name_is(name, "files")) {
            member = takt::read_unsigned(reader, result.files);
        } else if (core::json_name_is(name, "errors")) {
            member = takt::read_unsigned(reader, result.errors);
        } else if (core::json_name_is(name, "kept")) {
            member = takt::read_unsigned(reader, result.kept);
        } else if (core::json_name_is(name, "needs_restart")) {
            member = reader.read_bool(result.needs_restart);
        } else if (core::json_name_is(name, "message")) {
            member = core::read_json_string(reader, result.message);
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status) && !core::parse_outcome(outcome, result.outcome)) {
        status = takt::Status::kInvalidArgument;
    }
    return status;
}

[[nodiscard]] takt::Status read_summary(takt::JsonReader& reader, core::Summary& summary) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "dry_run")) {
            member = reader.read_bool(summary.dry_run);
        } else if (core::json_name_is(name, "cancelled")) {
            member = reader.read_bool(summary.cancelled);
        } else if (core::json_name_is(name, "freed_bytes")) {
            member = takt::read_unsigned(reader, summary.freed_bytes);
        } else if (core::json_name_is(name, "removed_bytes")) {
            member = takt::read_unsigned(reader, summary.removed_bytes);
        } else if (core::json_name_is(name, "items")) {
            member = takt::for_each_element(reader, [&](const std::size_t index) noexcept {
                core::ItemResult result{};
                const takt::Status element{(index < kMaxItems) ? read_item_result(reader, result)
                                                               : takt::Status::kResourceLimit};
                if (takt::is_ok(element)) {
                    summary.items.push_back(std::move(result));
                }
                return element;
            });
        } else {
            member = reader.skip_value();
        }
        return member;
    });
}

[[nodiscard]] takt::Status read_result(takt::JsonReader& reader, ServerMessage& message) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "cancelled")) {
            member = reader.read_bool(message.cancelled);
        } else if (core::json_name_is(name, "plan")) {
            message.has_plan = true;
            member = read_plan(reader, message.plan);
        } else if (core::json_name_is(name, "summary")) {
            message.has_summary = true;
            member = read_summary(reader, message.summary);
        } else {
            member = reader.skip_value();  // a scan's items: the window has them from its events
        }
        return member;
    });
}

[[nodiscard]] takt::Status read_error(takt::JsonReader& reader, ServerMessage& message) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "code")) {
            member = core::read_json_string(reader, message.error_code);
        } else if (core::json_name_is(name, "message")) {
            member = core::read_json_string(reader, message.error_message);
        } else {
            member = reader.skip_value();
        }
        return member;
    });
}

/// What a top-level member says about the kind of message: each kind has one member only it carries.
struct Seen final {
    bool hello{false};
    bool event{false};
    bool result{false};
    bool error{false};
};

[[nodiscard]] takt::Status read_top_member(takt::JsonReader& reader, const takt::Span<const char> name,
                                           ServerMessage& message, Seen& seen) {
    takt::Status member{takt::Status::kOk};
    if (core::json_name_is(name, "type")) {
        std::string type{};
        member = core::read_json_string(reader, type);
        seen.hello = type == "hello";
    } else if (core::json_name_is(name, "protocol")) {
        member = takt::read_unsigned32(reader, message.protocol);
    } else if (core::json_name_is(name, "version")) {
        member = core::read_json_string(reader, message.version);
    } else if (core::json_name_is(name, "uid")) {
        member = takt::read_unsigned32(reader, message.uid);
    } else if (core::json_name_is(name, "host")) {
        member = core::read_json_string(reader, message.host);
    } else if (core::json_name_is(name, "snapshot_tool")) {
        member = core::read_json_string(reader, message.snapshot_tool);
    } else if (core::json_name_is(name, "snapshot_program")) {
        member = core::read_json_string(reader, message.snapshot_program);
    } else if (core::json_name_is(name, "item_id")) {
        member = core::read_json_string(reader, message.item_id);
    } else if (core::json_name_is(name, "program")) {
        member = core::read_json_string(reader, message.program);
    } else if (core::json_name_is(name, "id")) {
        member = takt::read_unsigned(reader, message.id);
    } else if (core::json_name_is(name, "event")) {
        seen.event = true;
        member = core::read_json_string(reader, message.event);
    } else if (core::json_name_is(name, "items")) {
        member = read_items(reader, message.items);
    } else if (core::json_name_is(name, "index")) {
        member = read_unsigned_as(reader, message.index);
    } else if (core::json_name_is(name, "item")) {
        member = read_measurement(reader, message.measurement);
    } else if (core::json_name_is(name, "summary")) {
        message.has_summary = true;
        member = read_summary(reader, message.summary);
    } else if (core::json_name_is(name, "result")) {
        seen.result = true;
        member = read_result(reader, message);
    } else if (core::json_name_is(name, "error")) {
        seen.error = true;
        member = read_error(reader, message);
    } else {
        member = reader.skip_value();
    }
    return member;
}

[[nodiscard]] std::string request_line(const std::uint64_t id, const std::string_view method,
                                       const std::function<void(takt::JsonWriter&)>& params) {
    return core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("id");
        writer.unsigned_number(id);
        writer.key("method");
        writer.string(method);
        writer.key("params");
        writer.begin_object();
        if (params) {
            params(writer);
        }
        writer.end_object();
        writer.end_object();
    });
}

}  // namespace

takt::Status decode_server_message(const std::string_view line, ServerMessage& message) {
    ServerMessage read{};
    Seen seen{};
    takt::JsonReader reader{core::json_span(line)};
    takt::Status status{takt::for_each_member(
        reader, [&](const takt::Span<const char> name) noexcept { return read_top_member(reader, name, read, seen); })};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    const int kinds{static_cast<int>(seen.hello) + static_cast<int>(seen.event) + static_cast<int>(seen.result) +
                    static_cast<int>(seen.error)};
    if (takt::is_ok(status) && (kinds != 1)) {
        status = takt::Status::kInvalidArgument;
    }
    if (takt::is_ok(status)) {
        if (seen.hello) {
            read.kind = MessageKind::kHello;
        } else if (seen.event) {
            read.kind = MessageKind::kEvent;
        } else if (seen.result) {
            read.kind = MessageKind::kResult;
        } else {
            read.kind = MessageKind::kError;
        }
        message = std::move(read);
    }
    return status;
}

std::string encode_scan_request(const std::uint64_t id, const std::vector<core::Group>& groups) {
    return request_line(id, "scan", [&](takt::JsonWriter& writer) {
        if (!groups.empty()) {
            writer.key("groups");
            writer.begin_array(takt::JsonLayout::kInline);
            for (const core::Group group : groups) {
                writer.string(core::group_name(group));
            }
            writer.end_array();
        }
    });
}

std::string encode_plan_request(const std::uint64_t id, const std::vector<std::string>& items, const bool dry_run,
                                const bool trash) {
    return request_line(id, "plan", [&](takt::JsonWriter& writer) {
        writer.key("items");
        writer.begin_array(takt::JsonLayout::kInline);
        for (const std::string& item : items) {
            writer.string(item);
        }
        writer.end_array();
        writer.key("dry_run");
        writer.boolean(dry_run);
        writer.key("trash");
        writer.boolean(trash);
    });
}

std::string encode_clean_request(const std::uint64_t id, const std::string_view plan_id, const bool snapshot) {
    return request_line(id, "clean", [&](takt::JsonWriter& writer) {
        writer.key("plan_id");
        writer.string(plan_id);
        writer.key("snapshot");
        writer.boolean(snapshot);
    });
}

std::string encode_cancel_request(const std::uint64_t id, const std::uint64_t cancelled) {
    return request_line(id, "cancel", [&](takt::JsonWriter& writer) {
        writer.key("id");
        writer.unsigned_number(cancelled);
    });
}

std::string encode_shutdown_request(const std::uint64_t id) {
    return request_line(id, "shutdown", {});
}

}  // namespace house::server
