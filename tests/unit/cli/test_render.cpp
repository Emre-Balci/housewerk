#include <string>
#include <vector>

#include "cli/render.hpp"
#include "core/model/item_builder.hpp"
#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "test_framework.hpp"

namespace {

using house::cli::ScanEntry;
using house::core::Group;
using house::core::Item;
using house::core::ItemBuilder;
using house::core::Measurement;
using house::core::MeasureState;

[[nodiscard]] bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

[[nodiscard]] Item make_item(const std::string& id, const std::string& name, const Group group) {
    ItemBuilder builder{id, name, group};
    builder.action("delete").probe("size");
    return builder.take();
}

[[nodiscard]] Measurement measured(const std::uint64_t bytes, const MeasureState state = MeasureState::kMeasured) {
    Measurement measurement{};
    measurement.state = state;
    measurement.bytes = bytes;
    measurement.files = 1U;
    return measurement;
}

}  // namespace

TEST_CASE(scan_entries_are_ordered_by_group_then_by_provider_order) {
    const Item system{make_item("s.one", "System one", Group::kSystem)};
    const Item safe_a{make_item("a.one", "Safe A", Group::kSafe)};
    const Item safe_b{make_item("a.two", "Safe B", Group::kSafe)};
    const Measurement none{};
    std::vector<ScanEntry> entries{{&system, &none}, {&safe_a, &none}, {&safe_b, &none}};
    house::cli::sort_for_display(entries);
    CHECK(entries[0].item == &safe_a);
    CHECK(entries[1].item == &safe_b);
    CHECK(entries[2].item == &system);
}

TEST_CASE(scan_text_shows_sizes_notes_and_a_total_that_skips_shared_items) {
    const Item counted{make_item("a.one", "Thumbnails", Group::kSafe)};
    Item shared{make_item("a.two", "Inside the first", Group::kSafe)};
    shared.count_in_total = false;
    const Item gone{make_item("a.three", "Not installed", Group::kSafe)};
    const Measurement big{measured(2048U)};
    const Measurement inner{measured(1024U)};
    Measurement absent{};
    absent.state = MeasureState::kAbsent;
    const std::vector<ScanEntry> entries{{&counted, &big}, {&shared, &inner}, {&gone, &absent}};
    const std::string text{house::cli::render_scan_text(entries, 0U)};
    CHECK(has(text, "Thumbnails"));
    CHECK(has(text, "2.0 KiB"));
    CHECK(has(text, "Inside the first"));
    CHECK(!has(text, "Not installed"));
    CHECK(has(text, "Total: 2.0 KiB in 1 item\n"));
    CHECK(has(text, "1 item is not on this machine"));
}

TEST_CASE(sizes_say_when_they_are_estimates) {
    Measurement shared{measured(1024U)};
    shared.upper_bound = true;
    CHECK(house::cli::size_text(shared) == "up to 1.0 KiB");
    CHECK(house::cli::size_text(measured(1024U, MeasureState::kPartial)) == "at least 1.0 KiB");
    CHECK(house::cli::size_text(measured(1024U)) == "1.0 KiB");
    Measurement unavailable{};
    unavailable.state = MeasureState::kUnavailable;
    unavailable.note = "needs root";
    CHECK(house::cli::size_text(unavailable) == "-");
    CHECK(house::cli::state_note(unavailable) == "not measured: needs root");
    CHECK(house::cli::state_note(measured(1U)).empty());
}

TEST_CASE(scan_json_has_the_schema_the_items_and_the_total) {
    const Item item{make_item("a.one", "Thumbnails", Group::kSafe)};
    const Measurement measurement{measured(4096U)};
    const std::vector<ScanEntry> entries{{&item, &measurement}};
    const std::string json{house::cli::render_scan_json(entries)};
    CHECK(has(json, "\"schema\": 1"));
    CHECK(has(json, "\"id\": \"a.one\""));
    CHECK(has(json, "\"group\": \"safe\""));
    CHECK(has(json, "\"scope\": \"user\""));
    CHECK(has(json, "\"state\": \"measured\""));
    CHECK(has(json, "\"bytes\": 4096"));
    CHECK(has(json, "\"upper_bound\": false"));
    CHECK(has(json, "\"total_bytes\": 4096"));
    const std::string empty{house::cli::render_scan_json({})};
    CHECK(has(empty, "\"total_bytes\": 0"));
}

TEST_CASE(commands_are_written_out_in_full) {
    CHECK(house::cli::command_text({"/usr/bin/apt-get", "clean"}) == "/usr/bin/apt-get clean");
    CHECK(house::cli::command_text({"/bin/sh", "-c", "a b"}) == "/bin/sh -c 'a b'");
    CHECK(house::cli::command_text({"/bin/echo", ""}) == "/bin/echo ''");
    CHECK(house::cli::command_text({"/bin/echo", "it's"}) == "/bin/echo 'it'\\''s'");
}

namespace {

[[nodiscard]] house::core::Plan sample_plan() {
    house::core::Plan plan{};
    plan.id = "abc";
    house::core::ItemPlan folder{};
    folder.item_id = "a.one";
    house::core::PlannedRoot root{};
    root.path = "/home/ana/.cache/thumbnails";
    root.action = house::core::RootAction::kDeleteContents;
    root.bytes = 2048U;
    root.files = 3U;
    folder.roots.push_back(root);
    folder.estimated_bytes = 2048U;
    house::core::Skipped skipped{};
    skipped.path = "/home/ana/.cache/x";
    skipped.reason = house::core::SkipReason::kExcluded;
    skipped.detail = "excluded by you";
    folder.skipped.push_back(skipped);
    plan.items.push_back(folder);
    house::core::ItemPlan command{};
    command.item_id = "a.two";
    house::core::PlannedCommand run{};
    run.arguments = {"/usr/bin/apt-get", "clean"};
    run.description = "empties the package cache";
    command.commands.push_back(run);
    command.estimated_bytes = 1024U;
    plan.items.push_back(command);
    house::core::ItemPlan idle{};
    idle.item_id = "a.three";
    plan.items.push_back(idle);
    return plan;
}

}  // namespace

TEST_CASE(the_plan_text_lists_roots_commands_skips_and_the_total) {
    const std::vector<Item> items{make_item("a.one", "Thumbnails", Group::kSafe),
                                  make_item("a.two", "Package cache", Group::kSystem)};
    const house::core::Plan plan{sample_plan()};
    CHECK(house::cli::plan_work_count(plan) == 2U);
    const std::string text{house::cli::render_plan_text(plan, items)};
    CHECK(has(text, "Thumbnails (a.one)  about 2.0 KiB"));
    CHECK(has(text, "delete-contents /home/ana/.cache/thumbnails  2.0 KiB, 3 files"));
    CHECK(has(text, "skipped /home/ana/.cache/x: excluded (excluded by you)"));
    CHECK(has(text, "run /usr/bin/apt-get clean  (empties the package cache)"));
    CHECK(has(text, "a.three (a.three)  nothing to do"));
    CHECK(has(text, "Total: about 3.0 KiB in 2 items (an estimate)"));
}

TEST_CASE(the_summary_text_reports_freed_space_honestly) {
    const std::vector<Item> items{make_item("a.one", "Thumbnails", Group::kSafe)};
    house::core::Summary summary{};
    house::core::ItemResult result{};
    result.item_id = "a.one";
    result.outcome = house::core::Outcome::kCleaned;
    result.removed_bytes = 2048U;
    result.needs_restart = true;
    summary.items.push_back(result);
    summary.freed_bytes = 1024U;
    summary.removed_bytes = 2048U;
    const std::string text{house::cli::render_summary_text(summary, items, 0U)};
    CHECK(has(text, "Thumbnails"));
    CHECK(has(text, "cleaned"));
    CHECK(has(text, "Freed: 1.0 KiB (free space gained on disk)"));
    CHECK(has(text, "fill up again"));
    CHECK(has(text, "restart"));
    summary.dry_run = true;
    const std::string dry{house::cli::render_summary_text(summary, items, 0U)};
    CHECK(has(dry, "Dry run: nothing was changed; about 2.0 KiB would be removed."));
    CHECK(!has(dry, "Freed:"));
}

TEST_CASE(plan_json_carries_the_plan_and_the_summary) {
    const std::vector<Item> items{make_item("a.one", "Thumbnails", Group::kSafe)};
    const house::core::Plan plan{sample_plan()};
    const std::string only_plan{house::cli::render_plan_json(plan, items, nullptr)};
    CHECK(has(only_plan, "\"schema\": 1"));
    CHECK(has(only_plan, "\"action\": \"delete-contents\""));
    CHECK(has(only_plan, "\"reason\": \"excluded\""));
    CHECK(has(only_plan, "\"arguments\": [\"/usr/bin/apt-get\", \"clean\"]"));
    CHECK(!has(only_plan, "\"summary\""));
    house::core::Summary summary{};
    summary.freed_bytes = 5U;
    const std::string both{house::cli::render_plan_json(plan, items, &summary)};
    CHECK(has(both, "\"summary\""));
    CHECK(has(both, "\"freed_bytes\": 5"));
}
