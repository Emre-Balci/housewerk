#include "server/shapes.hpp"

#include <string>

namespace house::server {

namespace {

[[nodiscard]] std::string item_name(const std::vector<core::Item>& items, const std::string& id) {
    std::string name{id};
    for (const core::Item& item : items) {
        if (item.id == id) {
            name = item.name;
            break;
        }
    }
    return name;
}

void write_root(takt::JsonWriter& writer, const core::PlannedRoot& root) {
    writer.begin_object();
    writer.key("path");
    writer.string(root.path);
    writer.key("action");
    writer.string(core::root_action_name(root.action));
    writer.key("bytes");
    writer.unsigned_number(root.bytes);
    writer.key("files");
    writer.unsigned_number(root.files);
    writer.end_object();
}

void write_command(takt::JsonWriter& writer, const core::PlannedCommand& command) {
    writer.begin_object();
    writer.key("arguments");
    writer.begin_array(takt::JsonLayout::kInline);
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

void write_skipped(takt::JsonWriter& writer, const core::Skipped& skipped) {
    writer.begin_object();
    writer.key("path");
    writer.string(skipped.path);
    writer.key("reason");
    writer.string(core::skip_reason_name(skipped.reason));
    writer.key("detail");
    writer.string(skipped.detail);
    writer.end_object();
}

}  // namespace

void write_scan_item(takt::JsonWriter& writer, const core::Item& item, const core::Measurement& measurement) {
    writer.begin_object();
    writer.key("id");
    writer.string(item.id);
    writer.key("name");
    writer.string(item.name);
    writer.key("group");
    writer.string(core::group_name(item.group));
    writer.key("scope");
    writer.string(core::scope_name(item.scope));
    writer.key("state");
    writer.string(core::measure_state_name(measurement.state));
    writer.key("bytes");
    writer.unsigned_number(measurement.bytes);
    writer.key("files");
    writer.unsigned_number(measurement.files);
    writer.key("upper_bound");
    writer.boolean(measurement.upper_bound);
    writer.key("note");
    writer.string(measurement.note);
    writer.end_object();
}

void write_item_info(takt::JsonWriter& writer, const core::Item& item) {
    writer.begin_object();
    writer.key("id");
    writer.string(item.id);
    writer.key("name");
    writer.string(item.name);
    writer.key("description");
    writer.string(item.description);
    writer.key("group");
    writer.string(core::group_name(item.group));
    writer.key("scope");
    writer.string(core::scope_name(item.scope));
    writer.key("tags");
    writer.begin_array(takt::JsonLayout::kInline);
    for (const std::string& tag : item.tags) {
        writer.string(tag);
    }
    writer.end_array();
    writer.key("paths");
    writer.begin_array(takt::JsonLayout::kInline);
    for (const std::string& path : item.paths) {
        writer.string(path);
    }
    writer.end_array();
    writer.key("checked_by_default");
    writer.boolean(item.checked_by_default);
    writer.key("count_in_total");
    writer.boolean(item.count_in_total);
    writer.key("recyclable");
    writer.boolean(item.recyclable);
    writer.key("needs_restart_check");
    writer.boolean(item.needs_restart_check);
    writer.end_object();
}

void write_plan(takt::JsonWriter& writer, const core::Plan& plan, const std::vector<core::Item>& items) {
    writer.begin_object();
    writer.key("id");
    writer.string(plan.id);
    writer.key("created");
    writer.signed_number(plan.created_unix);
    writer.key("expires");
    writer.signed_number(plan.expires_unix);
    writer.key("dry_run");
    writer.boolean(plan.dry_run);
    writer.key("estimated_bytes");
    writer.unsigned_number(plan.estimated_bytes());
    writer.key("items");
    writer.begin_array();
    for (const core::ItemPlan& item : plan.items) {
        writer.begin_object();
        writer.key("id");
        writer.string(item.item_id);
        writer.key("name");
        writer.string(item_name(items, item.item_id));
        writer.key("estimated_bytes");
        writer.unsigned_number(item.estimated_bytes);
        writer.key("roots");
        writer.begin_array();
        for (const core::PlannedRoot& root : item.roots) {
            write_root(writer, root);
        }
        writer.end_array();
        writer.key("commands");
        writer.begin_array();
        for (const core::PlannedCommand& command : item.commands) {
            write_command(writer, command);
        }
        writer.end_array();
        writer.key("edits");
        writer.begin_array();
        for (const core::PlannedEdit& edit : item.edits) {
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
        writer.key("skipped");
        writer.begin_array();
        for (const core::Skipped& skipped : item.skipped) {
            write_skipped(writer, skipped);
        }
        writer.end_array();
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
}

void write_summary(takt::JsonWriter& writer, const core::Summary& summary, const std::vector<core::Item>& items) {
    writer.begin_object();
    writer.key("dry_run");
    writer.boolean(summary.dry_run);
    writer.key("cancelled");
    writer.boolean(summary.cancelled);
    writer.key("freed_bytes");
    writer.unsigned_number(summary.freed_bytes);
    writer.key("removed_bytes");
    writer.unsigned_number(summary.removed_bytes);
    writer.key("items");
    writer.begin_array();
    for (const core::ItemResult& result : summary.items) {
        writer.begin_object();
        writer.key("id");
        writer.string(result.item_id);
        writer.key("name");
        writer.string(item_name(items, result.item_id));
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
        writer.key("needs_restart");
        writer.boolean(result.needs_restart);
        writer.key("message");
        writer.string(result.message);
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
}

}  // namespace house::server
