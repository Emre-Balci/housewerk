#include "server/codec.hpp"

#include <utility>
#include <vector>

#include "core/json_text.hpp"
#include "server/json_parts.hpp"
#include "takt/json/json_reader.hpp"
#include "takt/json/json_writer.hpp"

namespace house::server {

namespace {

void write_root(takt::JsonWriter& writer, const core::PlannedRoot& root) {
    writer.begin_object();
    writer.key("path");
    writer.string(root.path);
    writer.key("action");
    writer.string(core::root_action_name(root.action));
    writer.key("device");
    writer.unsigned_number(root.identity.device);
    writer.key("inode");
    writer.unsigned_number(root.identity.inode);
    writer.key("folder");
    writer.boolean(root.identity.folder);
    writer.key("change_ns");
    writer.signed_number(root.identity.change_ns);
    writer.key("bytes");
    writer.unsigned_number(root.bytes);
    writer.key("files");
    writer.unsigned_number(root.files);
    writer.end_object();
}

void write_command(takt::JsonWriter& writer, const core::PlannedCommand& command) {
    writer.begin_object();
    writer.key("arguments");
    writer.begin_array();
    for (const std::string& argument : command.arguments) {
        writer.string(argument);
    }
    writer.end_array();
    writer.key("description");
    writer.string(command.description);
    writer.key("interruptible");
    writer.boolean(command.interruptible);
    writer.key("timeout_seconds");
    writer.unsigned_number(command.timeout_seconds);
    writer.end_object();
}

[[nodiscard]] takt::Status read_plan_member(takt::JsonReader& reader, const takt::Span<const char> name,
                                            WorkerRequest& request) {
    takt::Status member{takt::Status::kOk};
    core::ItemPlan& plan{request.plan};
    if (core::json_name_is(name, "item_id")) {
        member = core::read_json_string(reader, plan.item_id);
    } else if (core::json_name_is(name, "now")) {
        member = takt::read_signed(reader, request.now_unix);
    } else if (core::json_name_is(name, "min_age_seconds")) {
        member = takt::read_unsigned(reader, plan.min_age_seconds);
    } else if (core::json_name_is(name, "estimated_bytes")) {
        member = takt::read_unsigned(reader, plan.estimated_bytes);
    } else if (core::json_name_is(name, "keep_special")) {
        member = reader.read_bool(plan.keep_special);
    } else if (core::json_name_is(name, "roots")) {
        member = read_roots(reader, plan.roots);
    } else if (core::json_name_is(name, "edits")) {
        member = read_edits(reader, plan.edits);
    } else if (core::json_name_is(name, "commands")) {
        member = read_commands(reader, plan.commands);
    } else {
        member = reader.skip_value();
    }
    return member;
}

/// Reads the schema member, then the rest through @p read. @return kNotSupported for a newer schema.
template <typename Read>
[[nodiscard]] takt::Status read_document(const std::string_view json, const Read& read) {
    std::uint32_t schema{0U};
    takt::JsonReader reader{core::json_span(json)};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        return core::json_name_is(name, "schema") ? takt::read_unsigned32(reader, schema) : read(reader, name);
    })};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    if (takt::is_ok(status) && (schema != kSchema)) {
        status = (schema > kSchema) ? takt::Status::kNotSupported : takt::Status::kInvalidArgument;
    }
    return status;
}

}  // namespace

std::string encode_worker_request(const WorkerRequest& request) {
    return core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(kSchema);
        writer.key("item_id");
        writer.string(request.plan.item_id);
        writer.key("now");
        writer.signed_number(request.now_unix);
        writer.key("min_age_seconds");
        writer.unsigned_number(request.plan.min_age_seconds);
        writer.key("estimated_bytes");
        writer.unsigned_number(request.plan.estimated_bytes);
        writer.key("keep_special");
        writer.boolean(request.plan.keep_special);
        writer.key("roots");
        writer.begin_array();
        for (const core::PlannedRoot& root : request.plan.roots) {
            write_root(writer, root);
        }
        writer.end_array();
        writer.key("commands");
        writer.begin_array();
        for (const core::PlannedCommand& command : request.plan.commands) {
            write_command(writer, command);
        }
        writer.end_array();
        writer.key("edits");
        writer.begin_array();
        for (const core::PlannedEdit& edit : request.plan.edits) {
            writer.begin_object();
            writer.key("path");
            writer.string(edit.path);
            writer.key("key");
            writer.string(edit.key);
            writer.key("value");
            writer.string(edit.value);
            writer.key("description");
            writer.string(edit.description);
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    });
}

takt::Status decode_worker_request(const std::string_view json, WorkerRequest& request) {
    WorkerRequest read{};
    const takt::Status status{read_document(json, [&](takt::JsonReader& reader, const takt::Span<const char> name) {
        return read_plan_member(reader, name, read);
    })};
    if (takt::is_ok(status)) {
        request = std::move(read);
    }
    return status;
}

std::string encode_item_result(const core::ItemResult& result) {
    return core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(kSchema);
        writer.key("item_id");
        writer.string(result.item_id);
        writer.key("outcome");
        writer.string(core::outcome_name(result.outcome));
        writer.key("removed_bytes");
        writer.unsigned_number(result.removed_bytes);
        writer.key("files");
        writer.unsigned_number(result.files);
        writer.key("errors");
        writer.unsigned_number(result.errors);
        writer.key("kept");
        writer.unsigned_number(result.kept);
        writer.key("message");
        writer.string(result.message);
        writer.key("needs_restart");
        writer.boolean(result.needs_restart);
        writer.end_object();
    });
}

takt::Status decode_item_result(const std::string_view json, core::ItemResult& result) {
    core::ItemResult read{};
    std::string outcome{};
    takt::Status status{read_document(json, [&](takt::JsonReader& reader, const takt::Span<const char> name) {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "item_id")) {
            member = core::read_json_string(reader, read.item_id);
        } else if (core::json_name_is(name, "outcome")) {
            member = core::read_json_string(reader, outcome);
        } else if (core::json_name_is(name, "removed_bytes")) {
            member = takt::read_unsigned(reader, read.removed_bytes);
        } else if (core::json_name_is(name, "files")) {
            member = takt::read_unsigned(reader, read.files);
        } else if (core::json_name_is(name, "errors")) {
            member = takt::read_unsigned(reader, read.errors);
        } else if (core::json_name_is(name, "kept")) {
            member = takt::read_unsigned(reader, read.kept);
        } else if (core::json_name_is(name, "message")) {
            member = core::read_json_string(reader, read.message);
        } else if (core::json_name_is(name, "needs_restart")) {
            member = reader.read_bool(read.needs_restart);
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status) && !core::parse_outcome(outcome, read.outcome)) {
        status = takt::Status::kInvalidArgument;
    }
    if (takt::is_ok(status)) {
        result = std::move(read);
    }
    return status;
}

}  // namespace house::server
