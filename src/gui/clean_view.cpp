#include "gui/clean_view.hpp"

#include <algorithm>
#include <utility>

#include "core/engine/cleaner.hpp"
#include "core/format.hpp"
#include "core/text.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

/// "1 item" or "3 items": @p one and @p other are the two patterns, each with {0} for the number.
[[nodiscard]] std::string count_text(const std::uint64_t count, const std::string_view one,
                                     const std::string_view other) {
    return core::fill((count == 1U) ? one : other, {std::to_string(count)});
}

[[nodiscard]] const core::ItemPlan* find_item_plan(const core::Plan& plan, const std::string& id) noexcept {
    for (const core::ItemPlan& item : plan.items) {
        if (item.item_id == id) {
            return &item;
        }
    }
    return nullptr;
}

}  // namespace

std::string item_title(const std::vector<Row>& rows, const std::string& id) {
    for (const Row& row : rows) {
        if (row.item.id == id) {
            return row.item.name.empty() ? id : row.item.name;
        }
    }
    return id;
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

std::string plan_item_estimate(const core::ItemPlan& item) {
    return item.has_work() ? fill(tr("about {0}"), {core::format_bytes(item.estimated_bytes)})
                           : std::string{tr("nothing to do")};
}

std::string plan_root_line(const core::PlannedRoot& root) {
    return fill(tr("{0} {1}  {2}, {3}"),
                {core::root_action_name(root.action), root.path, core::format_bytes(root.bytes),
                 count_text(root.files, tr("{0} file"), tr("{0} files"))});
}

std::string plan_command_line(const core::PlannedCommand& command) {
    std::string text{fill(tr("run {0}"), {command_text(command.arguments)})};
    if (!command.description.empty()) {
        text += fill(tr("  ({0})"), {command.description});
    }
    return text;
}

std::string plan_edit_line(const core::PlannedEdit& edit) {
    return fill(tr("set {0} = {1} in {2}"), {edit.key, edit.value, edit.path});
}

std::string plan_skipped_line(const core::Skipped& skipped) {
    std::string text{};
    if (skipped.path.empty()) {
        text = std::string{core::skip_reason_name(skipped.reason)};
    } else {
        text = fill(tr("{0}: {1}"), {skipped.path, core::skip_reason_name(skipped.reason)});
    }
    if (!skipped.detail.empty()) {
        text += fill(tr(" ({0})"), {skipped.detail});
    }
    return text;
}

std::size_t plan_work_count(const core::Plan& plan) noexcept {
    return static_cast<std::size_t>(std::count_if(plan.items.begin(), plan.items.end(),
                                                  [](const core::ItemPlan& item) noexcept { return item.has_work(); }));
}

std::string plan_total_line(const core::Plan& plan) {
    return fill(tr("Total: about {0} in {1} (an estimate)"),
                {core::format_bytes(plan.estimated_bytes()),
                 count_text(plan_work_count(plan), tr("{0} item"), tr("{0} items"))});
}

bool plan_uses_trash(const core::Plan& plan) noexcept {
    for (const core::ItemPlan& item : plan.items) {
        for (const core::PlannedRoot& root : item.roots) {
            if (root.action == core::RootAction::kTrash) {
                return true;
            }
        }
    }
    return false;
}

ProgressView progress_of(const AppState& state) {
    ProgressView view{};
    const std::size_t total{state.plan.items.size()};
    const std::size_t done{std::min(state.cleaned.size(), total)};
    view.counts =
        fill(tr("{0} of {1} done"), {std::to_string(done), count_text(total, tr("{0} item"), tr("{0} items"))});
    view.fraction = (total == 0U) ? 0.0F : (static_cast<float>(done) / static_cast<float>(total));
    std::uint64_t removed{0U};
    for (const core::ItemResult& result : state.cleaned) {
        removed += result.removed_bytes;
    }
    view.removed = fill(state.plan.dry_run ? tr("Would remove so far: {0}") : tr("Removed so far: {0}"),
                        {core::format_bytes(removed)});
    if (state.snapshotting) {
        view.headline = std::string{tr("Taking a snapshot first...")};
        view.can_cancel = false;
        view.cancel_note = std::string{tr("A snapshot cannot be cancelled half way: it finishes first.")};
        return view;
    }
    if (state.current_item.empty()) {
        view.headline = std::string{tr("Starting...")};
    } else {
        view.headline = fill(tr("Cleaning: {0}"), {item_title(state.rows, state.current_item)});
        const core::ItemPlan* const item{find_item_plan(state.plan, state.current_item)};
        if (item != nullptr) {
            std::size_t more{0U};
            if (!item->roots.empty()) {
                view.where = item->roots.front().path;
                more = item->roots.size() - 1U + item->commands.size();
            } else if (!item->commands.empty()) {
                view.where = command_text(item->commands.front().arguments);
                more = item->commands.size() - 1U;
            }
            if ((more > 0U) && !view.where.empty()) {
                view.where += fill(tr("  and {0} more"), {std::to_string(more)});
            }
        }
    }
    view.cancel_note = std::string{
        tr("Cancel stops after the step that is running: a step that cannot be interrupted (removing packages) "
           "finishes first, and what was already removed stays removed.")};
    return view;
}

Tone outcome_tone(const core::Outcome outcome) noexcept {
    switch (outcome) {
        case core::Outcome::kFailed:
            return Tone::kBad;
        case core::Outcome::kPartial:
        case core::Outcome::kSkipped:
        case core::Outcome::kCancelled:
            return Tone::kWarn;
        case core::Outcome::kCleaned:
            return Tone::kGood;
        case core::Outcome::kNothingToDo:
        case core::Outcome::kDryRun:
            return Tone::kNeutral;
    }
    return Tone::kNeutral;
}

std::string outcome_words(const core::Outcome outcome) {
    switch (outcome) {
        case core::Outcome::kCleaned:
            return std::string{tr("cleaned")};
        case core::Outcome::kPartial:
            return std::string{tr("partly cleaned")};
        case core::Outcome::kNothingToDo:
            return std::string{tr("nothing to do")};
        case core::Outcome::kSkipped:
            return std::string{tr("skipped")};
        case core::Outcome::kFailed:
            return std::string{tr("failed")};
        case core::Outcome::kCancelled:
            return std::string{tr("cancelled")};
        case core::Outcome::kDryRun:
            return std::string{tr("would be removed (dry run)")};
    }
    return std::string{core::outcome_name(outcome)};
}

std::vector<SummaryRow> summary_rows(const core::Summary& summary, const std::vector<Row>& rows) {
    core::Summary ordered{summary};
    core::order_summary(ordered);
    std::vector<SummaryRow> result{};
    result.reserve(ordered.items.size());
    for (const core::ItemResult& item : ordered.items) {
        SummaryRow row{};
        row.title = item_title(rows, item.item_id);
        row.outcome = outcome_words(item.outcome);
        row.tone = outcome_tone(item.outcome);
        row.removed = core::format_bytes(item.removed_bytes);
        row.message = item.message;
        result.push_back(std::move(row));
    }
    return result;
}

std::string summary_freed_line(const core::Summary& summary) {
    if (summary.dry_run) {
        return fill(tr("Dry run: about {0} would be removed (an estimate)"),
                    {core::format_bytes(summary.removed_bytes)});
    }
    return fill(tr("Freed: {0} (free space gained on disk)"), {core::format_bytes(summary.freed_bytes)});
}

std::vector<std::string> summary_notes(const core::Summary& summary, const std::vector<Row>& rows,
                                       const bool used_trash, const bool snapshot_taken) {
    std::vector<std::string> notes{};
    if (summary.dry_run) {
        notes.emplace_back(tr("Dry run: nothing was changed."));
    } else {
        notes.emplace_back(tr("Caches and leftovers fill up again as programs run."));
        if (used_trash) {
            notes.emplace_back(tr("The files went to the trash: the space comes back when the trash is emptied."));
        }
        if (snapshot_taken) {
            notes.emplace_back(tr("A snapshot of the system was taken before cleaning."));
        }
    }
    if (summary.cancelled) {
        notes.emplace_back(tr("Cancelled: the items after the last one shown were not cleaned."));
    }
    std::string restart{};
    for (const core::ItemResult& result : summary.items) {
        if (result.needs_restart) {
            restart += restart.empty() ? "" : ", ";
            restart += item_title(rows, result.item_id);
        }
    }
    if (!restart.empty()) {
        notes.push_back(fill(tr("A restart of the program is needed to finish: {0}."), {restart}));
    }
    return notes;
}

}  // namespace house::gui
