// What the plan, progress and summary windows say.

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "core/model/item_builder.hpp"
#include "gui/clean_view.hpp"
#include "test_framework.hpp"

using house::core::Outcome;
using house::gui::AppState;
using house::gui::Row;
using house::gui::Tone;

namespace {

[[nodiscard]] std::vector<Row> rows_of(const std::vector<std::pair<std::string, std::string>>& named) {
    std::vector<Row> rows{};
    for (const auto& [id, name] : named) {
        Row row{};
        row.item = house::core::ItemBuilder{id, name, house::core::Group::kSafe}.action("delete").take();
        rows.push_back(std::move(row));
    }
    return rows;
}

[[nodiscard]] house::core::ItemResult result_of(const std::string& id, const Outcome outcome,
                                                const std::uint64_t bytes) {
    house::core::ItemResult result{};
    result.item_id = id;
    result.outcome = outcome;
    result.removed_bytes = bytes;
    return result;
}

[[nodiscard]] bool contains(const std::vector<std::string>& lines, const std::string& part) {
    return std::any_of(lines.begin(), lines.end(),
                       [&part](const std::string& line) { return line.find(part) != std::string::npos; });
}

}  // namespace

TEST_CASE(plan_lines_word_roots_commands_edits_and_skips) {
    house::core::PlannedRoot root{};
    root.path = "/home/a/.cache/x";
    root.action = house::core::RootAction::kDeleteContents;
    root.bytes = 2048U;
    root.files = 1U;
    CHECK(house::gui::plan_root_line(root) == "delete-contents /home/a/.cache/x  2.0 KiB, 1 file");

    house::core::PlannedCommand command{};
    command.arguments = {"/usr/bin/apt-get", "clean", "a b"};
    command.description = "empties the package cache";
    CHECK(house::gui::plan_command_line(command) == "run /usr/bin/apt-get clean 'a b'  (empties the package cache)");

    house::core::PlannedEdit edit{};
    edit.path = "/etc/x.json";
    edit.key = "k";
    edit.value = "true";
    CHECK(house::gui::plan_edit_line(edit) == "set k = true in /etc/x.json");

    house::core::Skipped skipped{};
    skipped.reason = house::core::SkipReason::kTooNew;
    skipped.detail = "3 days old";
    CHECK(house::gui::plan_skipped_line(skipped) == "too-new (3 days old)");
    skipped.path = "/tmp/x";
    CHECK(house::gui::plan_skipped_line(skipped).rfind("/tmp/x: ", 0U) == 0U);
}

TEST_CASE(plan_totals_count_items_with_work_and_find_the_trash) {
    house::core::Plan plan{};
    house::core::ItemPlan with_work{};
    with_work.item_id = "a";
    with_work.estimated_bytes = 1024U;
    house::core::PlannedRoot root{};
    root.action = house::core::RootAction::kDelete;
    with_work.roots.push_back(root);
    house::core::ItemPlan without{};
    without.item_id = "b";
    plan.items = {with_work, without};
    CHECK(house::gui::plan_work_count(plan) == 1U);
    CHECK(house::gui::plan_item_estimate(with_work) == "about 1.0 KiB");
    CHECK(house::gui::plan_item_estimate(without) == "nothing to do");
    CHECK(house::gui::plan_total_line(plan) == "Total: about 1.0 KiB in 1 item (an estimate)");
    CHECK(!house::gui::plan_uses_trash(plan));
    plan.items[0].roots[0].action = house::core::RootAction::kTrash;
    CHECK(house::gui::plan_uses_trash(plan));
}

TEST_CASE(progress_names_the_item_the_path_and_how_far) {
    AppState state{};
    state.rows = rows_of({{"a", "Alpha cache"}, {"b", "Beta"}});
    house::core::ItemPlan first{};
    first.item_id = "a";
    house::core::PlannedRoot root{};
    root.path = "/home/u/.cache/alpha";
    first.roots = {root, root};
    house::core::ItemPlan second{};
    second.item_id = "b";
    state.plan.items = {first, second};
    state.cleaning = 1U;

    house::gui::ProgressView view{house::gui::progress_of(state)};
    CHECK(view.headline == "Starting...");
    CHECK(view.fraction < 0.01F);

    state.current_item = "a";
    view = house::gui::progress_of(state);
    CHECK(view.headline == "Cleaning: Alpha cache");
    CHECK(view.where == "/home/u/.cache/alpha  and 1 more");
    CHECK(view.counts == "0 of 2 items done");
    CHECK(view.can_cancel);

    state.cleaned.push_back(result_of("a", Outcome::kCleaned, 3072U));
    state.current_item = "b";
    view = house::gui::progress_of(state);
    CHECK(view.counts == "1 of 2 items done");
    CHECK((view.fraction > 0.49F) && (view.fraction < 0.51F));
    CHECK(view.removed == "Removed so far: 3.0 KiB");

    state.snapshotting = true;
    view = house::gui::progress_of(state);
    CHECK(view.headline == "Taking a snapshot first...");
    CHECK(!view.can_cancel);

    state.snapshotting = false;
    state.plan.dry_run = true;
    CHECK(house::gui::progress_of(state).removed == "Would remove so far: 3.0 KiB");
}

TEST_CASE(summary_rows_come_in_the_order_of_the_engine_with_words_and_tones) {
    const std::vector<Row> rows{rows_of({{"ok.small", "Small"}, {"ok.big", "Big"}, {"bad", "Bad one"}})};
    house::core::Summary summary{};
    summary.items = {result_of("ok.small", Outcome::kCleaned, 10U), result_of("ok.big", Outcome::kCleaned, 5000U),
                     result_of("nothing", Outcome::kNothingToDo, 0U), result_of("bad", Outcome::kFailed, 0U)};
    summary.items[3].message = "permission denied";
    const std::vector<house::gui::SummaryRow> view{house::gui::summary_rows(summary, rows)};
    REQUIRE(view.size() == 4U);
    CHECK(view[0].title == "Bad one");
    CHECK(view[0].outcome == "failed");
    CHECK(view[0].tone == Tone::kBad);
    CHECK(view[0].message == "permission denied");
    CHECK(view[1].title == "Big");  // cleaned: most space first
    CHECK(view[1].tone == Tone::kGood);
    CHECK(view[1].removed == "4.9 KiB");
    CHECK(view[2].title == "Small");
    CHECK(view[3].title == "nothing");  // not in the rows: its id
    CHECK(view[3].tone == Tone::kNeutral);
    CHECK(house::gui::outcome_tone(Outcome::kPartial) == Tone::kWarn);
    CHECK(house::gui::outcome_words(Outcome::kPartial) == "partly cleaned");
    CHECK(house::gui::outcome_words(Outcome::kDryRun) == "would be removed (dry run)");
}

TEST_CASE(summary_notes_are_honest_about_what_happened) {
    const std::vector<Row> rows{rows_of({{"ff", "Firefox"}})};
    house::core::Summary summary{};
    summary.freed_bytes = 2048U;
    summary.items = {result_of("ff", Outcome::kPartial, 100U)};
    summary.items[0].needs_restart = true;
    CHECK(house::gui::summary_freed_line(summary) == "Freed: 2.0 KiB (free space gained on disk)");

    std::vector<std::string> notes{house::gui::summary_notes(summary, rows, true, true)};
    CHECK(contains(notes, "fill up again"));
    CHECK(contains(notes, "when the trash is emptied"));
    CHECK(contains(notes, "snapshot"));
    CHECK(contains(notes, "restart of the program is needed to finish: Firefox."));
    CHECK(!contains(notes, "Cancelled"));

    notes = house::gui::summary_notes(summary, rows, false, false);
    CHECK(!contains(notes, "trash"));
    CHECK(!contains(notes, "snapshot"));

    summary.cancelled = true;
    CHECK(contains(house::gui::summary_notes(summary, rows, false, false), "Cancelled"));

    summary.cancelled = false;
    summary.dry_run = true;
    summary.removed_bytes = 4096U;
    CHECK(house::gui::summary_freed_line(summary) == "Dry run: about 4.0 KiB would be removed (an estimate)");
    notes = house::gui::summary_notes(summary, rows, true, true);
    CHECK(contains(notes, "Dry run: nothing was changed."));
    CHECK(!contains(notes, "fill up again"));
    CHECK(!contains(notes, "trash"));
}
