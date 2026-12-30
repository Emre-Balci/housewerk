#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "cli/selection.hpp"
#include "core/model/item_builder.hpp"
#include "takt/containers/span.hpp"
#include "test_framework.hpp"

namespace {

using house::cli::CleanDecision;
using house::cli::CommandKind;
using house::cli::CommandOptions;
using house::cli::SelectionKind;
using house::core::Group;
using house::core::Item;
using house::core::ItemBuilder;
using house::core::Measurement;

/// Parses @p arguments for @p kind. @return the status; @p error has the reason when it is not kOk.
[[nodiscard]] takt::Status parse(const CommandKind kind, const std::vector<std::string_view>& arguments,
                                 CommandOptions& options, std::string& error) {
    return house::cli::parse_command_options(
        kind, takt::Span<const std::string_view>{arguments.data(), arguments.size()}, options, error);
}

[[nodiscard]] bool refused(const CommandKind kind, const std::vector<std::string_view>& arguments) {
    CommandOptions options{};
    std::string error{};
    return (parse(kind, arguments, options, error) == takt::Status::kInvalidArgument) && !error.empty();
}

[[nodiscard]] Item make_item(const std::string& id, const Group group, const bool checked,
                             const std::string& tag = std::string{}) {
    ItemBuilder builder{id, id, group};
    builder.action("delete").probe("size").checked_by_default(checked);
    if (!tag.empty()) {
        builder.tag(tag);
    }
    return builder.take();
}

[[nodiscard]] std::vector<Item> sample_items() {
    std::vector<Item> items{};
    items.push_back(make_item("a.thumbs", Group::kSafe, true, "browser"));
    items.push_back(make_item("b.build", Group::kDeveloper, false, "build"));
    items.push_back(make_item("c.logs", Group::kSystem, true));
    items.push_back(make_item("d.apt", Group::kPackages, false, "build"));
    return items;
}

}  // namespace

TEST_CASE(split_list_splits_at_commas_and_refuses_empty_parts) {
    std::vector<std::string> parts{};
    CHECK(house::cli::split_list("safe,developer", parts));
    CHECK(parts == (std::vector<std::string>{"safe", "developer"}));
    std::vector<std::string> single{};
    CHECK(house::cli::split_list("safe", single));
    CHECK(single.size() == 1U);
    std::vector<std::string> twice{};
    CHECK(house::cli::split_list("a,a", twice));
    CHECK(twice.size() == 1U);
    std::vector<std::string> bad{};
    CHECK(!house::cli::split_list("", bad));
    CHECK(!house::cli::split_list("a,,b", bad));
    CHECK(!house::cli::split_list(",a", bad));
    CHECK(!house::cli::split_list("a,", bad));
}

TEST_CASE(scan_options_are_read) {
    CommandOptions options{};
    std::string error{};
    CHECK(parse(CommandKind::kScan,
                {"--json", "--group=safe,developer", "--tag=browser", "--mount=/", "--user=ana,bob",
                 "--custom-items=/tmp/x.json"},
                options, error) == takt::Status::kOk);
    CHECK(options.json);
    CHECK(options.groups == (std::vector<Group>{Group::kSafe, Group::kDeveloper}));
    CHECK(options.tags == (std::vector<std::string>{"browser"}));
    CHECK(options.mount == "/");
    CHECK(options.users == (std::vector<std::string>{"ana", "bob"}));
    CHECK(options.custom_items == "/tmp/x.json");
    CHECK(!options.all_users);
    CHECK(parse(CommandKind::kScan, {}, options, error) == takt::Status::kOk);
    CHECK(options.groups.empty());
}

TEST_CASE(scan_refuses_what_it_does_not_understand) {
    CHECK(refused(CommandKind::kScan, {"--group=nonsense"}));
    CHECK(refused(CommandKind::kScan, {"--group="}));
    CHECK(refused(CommandKind::kScan, {"--group"}));
    CHECK(refused(CommandKind::kScan, {"--group=safe", "--group=system"}));
    CHECK(refused(CommandKind::kScan, {"--json=1"}));
    CHECK(refused(CommandKind::kScan, {"--user=ana", "--all-users"}));
    CHECK(refused(CommandKind::kScan, {"--bogus"}));
    CHECK(refused(CommandKind::kScan, {"extra"}));
    CHECK(refused(CommandKind::kScan, {"--", "--json"}));
    // Options of plan and clean are not scan's.
    CHECK(refused(CommandKind::kScan, {"--yes"}));
    CHECK(refused(CommandKind::kScan, {"--item=a.b"}));
    CHECK(refused(CommandKind::kScan, {"--dry-run"}));
}

TEST_CASE(clean_needs_exactly_one_kind_of_selection) {
    CommandOptions options{};
    std::string error{};
    CHECK(refused(CommandKind::kClean, {}));
    CHECK(refused(CommandKind::kClean, {"--yes"}));
    CHECK(refused(CommandKind::kPlan, {}));
    CHECK(refused(CommandKind::kClean, {"--group=safe", "--ticked"}));
    CHECK(refused(CommandKind::kClean, {"--group=safe", "--item=a.b"}));
    CHECK(refused(CommandKind::kClean, {"--item=a.b", "--ticked"}));
    CHECK(parse(CommandKind::kClean, {"--group=safe"}, options, error) == takt::Status::kOk);
    CHECK(options.selection() == SelectionKind::kGroups);
    CHECK(parse(CommandKind::kClean, {"--ticked"}, options, error) == takt::Status::kOk);
    CHECK(options.selection() == SelectionKind::kTicked);
    CHECK(parse(CommandKind::kPlan, {"--item=user.cache.thumbnails@ana", "--item=b.c", "--item=b.c"}, options, error) ==
          takt::Status::kOk);
    CHECK(options.selection() == SelectionKind::kItems);
    CHECK(options.items == (std::vector<std::string>{"user.cache.thumbnails@ana", "b.c"}));
}

TEST_CASE(a_scheduled_clean_takes_the_ticked_items_of_its_groups) {
    CommandOptions options{};
    std::string error{};
    REQUIRE(parse(CommandKind::kClean, {"--scheduled", "--ticked", "--group=safe,developer"}, options, error) ==
            takt::Status::kOk);
    CHECK(options.scheduled);
    CHECK(options.yes);  // nobody is there to be asked
    CHECK(options.selection() == SelectionKind::kTicked);
    CHECK(options.groups.size() == 2U);
    CHECK(parse(CommandKind::kClean, {"--scheduled", "--ticked"}, options, error) == takt::Status::kOk);
    CHECK(refused(CommandKind::kClean, {"--scheduled", "--group=safe"}));
    CHECK(refused(CommandKind::kClean, {"--scheduled", "--item=a.b"}));
    CHECK(refused(CommandKind::kClean, {"--scheduled", "--ticked", "--item=a.b"}));
    CHECK(refused(CommandKind::kPlan, {"--scheduled", "--ticked"}));
    // Without --scheduled, --group and --ticked still exclude each other.
    CHECK(refused(CommandKind::kClean, {"--group=safe", "--ticked"}));
}

TEST_CASE(clean_options_are_read_and_checked) {
    CommandOptions options{};
    std::string error{};
    CHECK(parse(CommandKind::kClean, {"--group=safe", "--dry-run", "--yes", "--trash", "--mount=/home"}, options,
                error) == takt::Status::kOk);
    CHECK(options.dry_run);
    CHECK(options.yes);
    CHECK(options.trash);
    CHECK(options.mount == "/home");
    CHECK(refused(CommandKind::kClean, {"--item=Not An Id"}));
    CHECK(refused(CommandKind::kClean, {"--group=safe", "--tag=browser"}));
    // JSON on stdout leaves no room for a question: --yes or --dry-run is required for clean, not for plan.
    CHECK(refused(CommandKind::kClean, {"--group=safe", "--json"}));
    CHECK(parse(CommandKind::kClean, {"--group=safe", "--json", "--yes"}, options, error) == takt::Status::kOk);
    CHECK(parse(CommandKind::kClean, {"--group=safe", "--json", "--dry-run"}, options, error) == takt::Status::kOk);
    CHECK(parse(CommandKind::kPlan, {"--group=safe", "--json"}, options, error) == takt::Status::kOk);
}

TEST_CASE(the_plan_is_for_a_person_unless_yes_runs_without_a_terminal) {
    using house::cli::plan_is_interactive;
    CHECK(plan_is_interactive(false, true));
    CHECK(plan_is_interactive(true, true));    // --yes on a terminal is still a person's choice
    CHECK(!plan_is_interactive(true, false));  // --yes without a terminal: nobody watches
    CHECK(plan_is_interactive(false, false));  // no --yes, no terminal: the plan is shown, then clean aborts
}

TEST_CASE(clean_asks_goes_on_or_aborts) {
    using house::cli::decide_clean;
    CHECK(decide_clean(false, false, true) == CleanDecision::kAsk);
    CHECK(decide_clean(false, false, false) == CleanDecision::kAbort);
    CHECK(decide_clean(false, true, true) == CleanDecision::kClean);
    CHECK(decide_clean(false, true, false) == CleanDecision::kClean);
    CHECK(decide_clean(true, false, false) == CleanDecision::kClean);
    CHECK(decide_clean(true, false, true) == CleanDecision::kClean);
}

TEST_CASE(items_are_chosen_by_group_and_tag) {
    const std::vector<Item> items{sample_items()};
    using house::cli::indexes_in;
    CHECK(indexes_in(items, {}, {}) == (std::vector<std::size_t>{0U, 1U, 2U, 3U}));
    CHECK(indexes_in(items, {Group::kSafe, Group::kSystem}, {}) == (std::vector<std::size_t>{0U, 2U}));
    CHECK(indexes_in(items, {}, {"build"}) == (std::vector<std::size_t>{1U, 3U}));
    CHECK(indexes_in(items, {}, {"browser", "build"}) == (std::vector<std::size_t>{0U, 1U, 3U}));
    CHECK(indexes_in(items, {Group::kDeveloper}, {"browser"}).empty());
    CHECK(house::cli::first_unknown_tag(items, {"build", "browser"}).empty());
    CHECK(house::cli::first_unknown_tag(items, {"build", "nope"}) == "nope");
}

TEST_CASE(items_are_chosen_by_id) {
    const std::vector<Item> items{sample_items()};
    std::string missing{"x"};
    CHECK(house::cli::indexes_of_ids(items, {"d.apt", "a.thumbs"}, missing) == (std::vector<std::size_t>{3U, 0U}));
    CHECK(missing.empty());
    const std::vector<std::size_t> found{house::cli::indexes_of_ids(items, {"a.thumbs", "nope.item"}, missing)};
    CHECK(missing == "nope.item");
    CHECK(found == (std::vector<std::size_t>{0U}));
}

TEST_CASE(ticked_items_follow_the_defaults_and_the_settings) {
    const std::vector<Item> items{sample_items()};
    using house::cli::indexes_ticked;
    CHECK(indexes_ticked(items, {}, {}) == (std::vector<std::size_t>{0U, 2U}));
    CHECK(indexes_ticked(items, {"b.build"}, {"c.logs"}) == (std::vector<std::size_t>{0U, 1U}));
    CHECK(indexes_ticked(items, {"a.thumbs"}, {"a.thumbs"}).size() == 1U);  // unticked wins
}

TEST_CASE(mount_keeps_the_items_on_that_device) {
    std::vector<Measurement> measurements(3U);
    measurements[0].device = 7U;
    measurements[1].device = 9U;
    measurements[2].device = 0U;
    const std::vector<std::size_t> indexes{4U, 5U, 6U};
    CHECK(house::cli::keep_on_device(indexes, measurements, 9U) == (std::vector<std::size_t>{5U}));
    CHECK(house::cli::keep_on_device(indexes, measurements, 7U) == (std::vector<std::size_t>{4U}));
    CHECK(house::cli::keep_on_device(indexes, measurements, 0U).empty());
}
