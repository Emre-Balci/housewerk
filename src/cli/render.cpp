#include "cli/render.hpp"

#include <algorithm>
#include <string_view>

#include "cli/format.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"
#include "server/shapes.hpp"

namespace house::cli {

using core::fill;
using core::tr;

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

[[nodiscard]] bool is_counted(const core::Measurement& measurement) noexcept {
    return (measurement.state == core::MeasureState::kMeasured) || (measurement.state == core::MeasureState::kPartial);
}

/// "1 item" or "3 items": @p one and @p other are the two patterns, each with {0} for the number.
[[nodiscard]] std::string count_text(const std::uint64_t count, const std::string_view one,
                                     const std::string_view other) {
    return fill((count == 1U) ? one : other, {std::to_string(count)});
}

}  // namespace

void sort_for_display(std::vector<ScanEntry>& entries) {
    std::stable_sort(entries.begin(), entries.end(), [](const ScanEntry& left, const ScanEntry& right) noexcept {
        return left.item->group < right.item->group;
    });
}

std::string size_text(const core::Measurement& measurement) {
    std::string text{"-"};
    if (is_counted(measurement)) {
        text = format_bytes(measurement.bytes);
        if (measurement.upper_bound) {
            text = fill(tr("up to {0}"), {text});
        } else if (measurement.state == core::MeasureState::kPartial) {
            text = fill(tr("at least {0}"), {text});
        } else {
            // A complete measurement.
        }
    }
    return text;
}

std::string state_note(const core::Measurement& measurement) {
    std::string note{};
    switch (measurement.state) {
        case core::MeasureState::kAbsent:
            note = std::string{tr("not on this machine")};
            break;
        case core::MeasureState::kPartial:
            note = std::string{tr("some of it could not be read")};
            break;
        case core::MeasureState::kUnavailable:
            note = std::string{tr("not measured")};
            break;
        case core::MeasureState::kFailed:
            note = std::string{tr("failed")};
            break;
        case core::MeasureState::kCancelled:
            note = std::string{tr("not measured (cancelled)")};
            break;
        case core::MeasureState::kPending:
            note = std::string{tr("not measured")};
            break;
        case core::MeasureState::kMeasured:
        default:
            break;
    }
    // The probe's own words, unless they only repeat what the state already says.
    if (!measurement.note.empty() && (measurement.note != note)) {
        note += note.empty() ? "" : ": ";
        note += measurement.note;
    }
    return note;
}

ScanTotal scan_total(const std::vector<ScanEntry>& entries) {
    ScanTotal total{};
    for (const ScanEntry& entry : entries) {
        if (entry.item->count_in_total && is_counted(*entry.measurement)) {
            total.bytes += entry.measurement->bytes;
            ++total.items;
            total.partly_estimated = total.partly_estimated || entry.measurement->upper_bound ||
                                     (entry.measurement->state == core::MeasureState::kPartial);
        }
    }
    return total;
}

std::string render_scan_text(const std::vector<ScanEntry>& entries, const std::uint32_t width) {
    Table table{};
    table.column(std::string{tr("Group")}, Align::kLeft);
    table.column(std::string{tr("Item")}, Align::kLeft);
    table.column(std::string{tr("Size")}, Align::kRight);
    table.column(std::string{tr("Note")}, Align::kLeft, true);
    std::size_t hidden{0U};
    for (const ScanEntry& entry : entries) {
        if (entry.measurement->state == core::MeasureState::kAbsent) {
            ++hidden;
        } else {
            table.row({std::string{core::group_name(entry.item->group)}, entry.item->name,
                       size_text(*entry.measurement), state_note(*entry.measurement)});
        }
    }
    std::string text{};
    if (table.empty()) {
        text = std::string{tr("Nothing found.")} + "\n";
    } else {
        text = table.render(width);
        const ScanTotal total{scan_total(entries)};
        const std::string items{count_text(total.items, tr("{0} item"), tr("{0} items"))};
        text += "\n";
        text += fill(total.partly_estimated ? tr("Total: about {0} in {1}") : tr("Total: {0} in {1}"),
                     {format_bytes(total.bytes), items});
        text += "\n";
    }
    if (hidden != 0U) {
        text += count_text(hidden, tr("{0} item is not on this machine (hidden)."),
                           tr("{0} items are not on this machine (hidden)."));
        text += "\n";
    }
    return text;
}

std::string render_scan_json(const std::vector<ScanEntry>& entries) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("items");
        writer.begin_array();
        for (const ScanEntry& entry : entries) {
            server::write_scan_item(writer, *entry.item, *entry.measurement);
        }
        writer.end_array();
        writer.key("total_bytes");
        writer.unsigned_number(scan_total(entries).bytes);
        writer.end_object();
    });
}

std::size_t plan_work_count(const core::Plan& plan) noexcept {
    return static_cast<std::size_t>(std::count_if(plan.items.begin(), plan.items.end(),
                                                  [](const core::ItemPlan& item) noexcept { return item.has_work(); }));
}

std::string command_text(const std::vector<std::string>& arguments) {
    std::string text{};
    for (const std::string& argument : arguments) {
        if (!text.empty()) {
            text += ' ';
        }
        const bool plain{!argument.empty() && (argument.find_first_of(" \t\n'\"\\$") == std::string::npos)};
        if (plain) {
            text += argument;
        } else {
            text += '\'';
            for (const char character : argument) {
                text += (character == '\'') ? std::string{"'\\''"} : std::string(1U, character);
            }
            text += '\'';
        }
    }
    return text;
}

std::string render_plan_text(const core::Plan& plan, const std::vector<core::Item>& items) {
    std::string text{plan.dry_run ? tr("Plan (dry run: nothing will be changed)") : tr("Plan")};
    text += "\n";
    for (const core::ItemPlan& item : plan.items) {
        text += "\n" + item_name(items, item.item_id) + " (" + item.item_id + ")";
        if (item.has_work()) {
            text += fill(tr("  about {0}"), {format_bytes(item.estimated_bytes)});
        } else {
            text += tr("  nothing to do");
        }
        text += "\n";
        for (const core::PlannedRoot& root : item.roots) {
            text += fill(tr("  {0} {1}  {2}, {3}"),
                         {core::root_action_name(root.action), root.path, format_bytes(root.bytes),
                          count_text(root.files, tr("{0} file"), tr("{0} files"))}) +
                    "\n";
        }
        for (const core::PlannedCommand& command : item.commands) {
            text += fill(tr("  run {0}"), {command_text(command.arguments)});
            if (!command.description.empty()) {
                text += fill(tr("  ({0})"), {command.description});
            }
            text += "\n";
        }
        for (const core::PlannedEdit& edit : item.edits) {
            text += fill(tr("  set {0} = {1} in {2}"), {edit.key, edit.value, edit.path}) + "\n";
        }
        for (const core::Skipped& skipped : item.skipped) {
            if (skipped.path.empty()) {
                text += fill(tr("  skipped: {0}"), {core::skip_reason_name(skipped.reason)});
            } else {
                text += fill(tr("  skipped {0}: {1}"), {skipped.path, core::skip_reason_name(skipped.reason)});
            }
            if (!skipped.detail.empty()) {
                text += fill(tr(" ({0})"), {skipped.detail});
            }
            text += "\n";
        }
    }
    text += "\n";
    text += fill(
        tr("Total: about {0} in {1} (an estimate)"),
        {format_bytes(plan.estimated_bytes()), count_text(plan_work_count(plan), tr("{0} item"), tr("{0} items"))});
    text += "\n";
    return text;
}

std::string render_summary_text(const core::Summary& summary, const std::vector<core::Item>& items,
                                const std::uint32_t width) {
    Table table{};
    table.column(std::string{tr("Item")}, Align::kLeft);
    table.column(std::string{tr("Result")}, Align::kLeft);
    table.column(std::string{summary.dry_run ? tr("Would remove") : tr("Removed")}, Align::kRight);
    table.column(std::string{tr("Message")}, Align::kLeft, true);
    std::string restart{};
    for (const core::ItemResult& result : summary.items) {
        const std::string name{item_name(items, result.item_id)};
        table.row({name, std::string{core::outcome_name(result.outcome)}, format_bytes(result.removed_bytes),
                   result.message});
        if (result.needs_restart) {
            restart += restart.empty() ? "" : ", ";
            restart += name;
        }
    }
    std::string text{};
    if (!table.empty()) {
        text = table.render(width) + "\n";
    }
    if (summary.dry_run) {
        text += fill(tr("Dry run: nothing was changed; about {0} would be removed."),
                     {format_bytes(summary.removed_bytes)});
        text += "\n";
    } else {
        text += fill(tr("Freed: {0} (free space gained on disk)"), {format_bytes(summary.freed_bytes)});
        text += "\n";
        text += tr("Caches and leftovers fill up again as programs run.");
        text += "\n";
    }
    if (summary.cancelled) {
        text += tr("Cancelled: the items after the last one shown were not cleaned.");
        text += "\n";
    }
    if (!restart.empty()) {
        text += fill(tr("A restart of the program is needed to finish: {0}."), {restart});
        text += "\n";
    }
    return text;
}

std::string render_plan_json(const core::Plan& plan, const std::vector<core::Item>& items,
                             const core::Summary* const summary) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("plan");
        server::write_plan(writer, plan, items);
        if (summary != nullptr) {
            writer.key("summary");
            server::write_summary(writer, *summary, items);
        }
        writer.end_object();
    });
}

}  // namespace house::cli
