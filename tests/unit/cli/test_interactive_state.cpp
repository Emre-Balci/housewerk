#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "cli/interactive_state.hpp"
#include "core/model/item_builder.hpp"
#include "test_framework.hpp"

namespace {

using house::cli::ListRow;
using house::cli::PromptCommand;
using house::cli::PromptLine;
using house::core::Group;
using house::core::Item;
using house::core::ItemBuilder;
using house::core::Measurement;
using house::core::MeasureState;
using Positions = std::vector<std::size_t>;

[[nodiscard]] Item make_item(const std::string& id, const Group group, const bool by_default) {
    ItemBuilder builder{id, id, group};
    builder.checked_by_default(by_default);
    return builder.take();
}

[[nodiscard]] Measurement measured(const std::uint64_t bytes, const MeasureState state = MeasureState::kMeasured) {
    Measurement measurement{};
    measurement.state = state;
    measurement.bytes = bytes;
    return measurement;
}

/// Parses @p text against a list of @p count items.
[[nodiscard]] takt::Status numbers(const std::string& text, const std::size_t count, Positions& positions) {
    std::string error{};
    return house::cli::parse_number_list(text, count, positions, error);
}

}  // namespace

TEST_CASE(number_lists_are_read) {
    Positions positions{};
    CHECK(numbers("3", 5U, positions) == takt::Status::kOk);
    CHECK(positions == (Positions{2U}));
    CHECK(numbers("2-4", 5U, positions) == takt::Status::kOk);
    CHECK(positions == (Positions{1U, 2U, 3U}));
    CHECK(numbers("1,4,2-3", 5U, positions) == takt::Status::kOk);
    CHECK(positions == (Positions{0U, 3U, 1U, 2U}));
    CHECK(numbers("5 1", 5U, positions) == takt::Status::kOk);
    CHECK(positions == (Positions{4U, 0U}));
    CHECK(numbers("2-2", 5U, positions) == takt::Status::kOk);
    CHECK(positions == (Positions{1U}));
}

TEST_CASE(number_lists_count_a_number_typed_twice_once) {
    Positions positions{};
    CHECK(numbers("2,2,1-3", 5U, positions) == takt::Status::kOk);
    CHECK(positions == (Positions{1U, 0U, 2U}));
}

TEST_CASE(number_lists_refuse_bad_numbers_and_bounds) {
    Positions positions{1U};
    std::string error{};
    CHECK(house::cli::parse_number_list("0", 5U, positions, error) == takt::Status::kInvalidArgument);
    CHECK(positions.empty());
    CHECK(!error.empty());
    CHECK(numbers("6", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers("1-6", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(positions.empty());
    CHECK(numbers("4-2", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers("1,x", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers("1-", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers("-3", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers("1-2-3", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers("+1", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers("99999999999999999999", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers(",", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers("", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(numbers("1", 0U, positions) == takt::Status::kInvalidArgument);
    // A bad part spoils the whole line: nothing is toggled by half.
    CHECK(numbers("1,2,9", 5U, positions) == takt::Status::kInvalidArgument);
    CHECK(positions.empty());
}

TEST_CASE(prompt_lines_are_read) {
    const PromptLine toggle{house::cli::parse_prompt_line("  2-3 ", 4U)};
    CHECK(toggle.command == PromptCommand::kToggle);
    CHECK(toggle.positions == (Positions{1U, 2U}));
    CHECK(house::cli::parse_prompt_line("", 4U).command == PromptCommand::kEmpty);
    CHECK(house::cli::parse_prompt_line("   ", 4U).command == PromptCommand::kEmpty);
    CHECK(house::cli::parse_prompt_line("a", 4U).command == PromptCommand::kAll);
    CHECK(house::cli::parse_prompt_line("N", 4U).command == PromptCommand::kNone);
    CHECK(house::cli::parse_prompt_line("l", 4U).command == PromptCommand::kList);
    CHECK(house::cli::parse_prompt_line("p", 4U).command == PromptCommand::kPlan);
    CHECK(house::cli::parse_prompt_line("c", 4U).command == PromptCommand::kClean);
    CHECK(house::cli::parse_prompt_line("s", 4U).command == PromptCommand::kSave);
    CHECK(house::cli::parse_prompt_line("h", 4U).command == PromptCommand::kHelp);
    CHECK(house::cli::parse_prompt_line("?", 4U).command == PromptCommand::kHelp);
    CHECK(house::cli::parse_prompt_line("q", 4U).command == PromptCommand::kQuit);
    const PromptLine group{house::cli::parse_prompt_line("g  Developer", 4U)};
    CHECK(group.command == PromptCommand::kGroup);
    CHECK(group.group == Group::kDeveloper);
}

TEST_CASE(prompt_lines_that_are_not_understood_say_why) {
    for (const char* const text : {"x", "quit", "a 1", "g", "g nonsense", "g reference", "9", "1-9", "0", "3-1"}) {
        const PromptLine line{house::cli::parse_prompt_line(text, 4U)};
        CHECK(line.command == PromptCommand::kInvalid);
        CHECK(!line.message.empty());
    }
    // Nothing is toggled when the list is empty.
    CHECK(house::cli::parse_prompt_line("1", 0U).command == PromptCommand::kInvalid);
}

TEST_CASE(rows_leave_out_absent_and_reference_items_and_follow_the_groups) {
    const std::vector<Item> items{make_item("a", Group::kDeveloper, false), make_item("b", Group::kSafe, true),
                                  make_item("c", Group::kSafe, true), make_item("d", Group::kReference, false),
                                  make_item("e", Group::kSystem, false)};
    const std::vector<Measurement> measurements{measured(1U), measured(2U), measured(0U, MeasureState::kAbsent),
                                                measured(4U), measured(5U)};
    const std::vector<ListRow> rows{house::cli::make_rows(items, measurements)};
    REQUIRE(rows.size() == 3U);
    CHECK(rows[0].item_index == 1U);
    CHECK(rows[1].item_index == 0U);
    CHECK(rows[2].item_index == 4U);
}

TEST_CASE(ticks_follow_the_item_indexes_and_toggle) {
    const std::vector<Item> items{make_item("a", Group::kSafe, true), make_item("b", Group::kSafe, false),
                                  make_item("c", Group::kDeveloper, false)};
    const std::vector<Measurement> measurements{measured(1U), measured(2U), measured(3U)};
    const std::vector<ListRow> rows{house::cli::make_rows(items, measurements)};
    std::vector<bool> ticks{house::cli::ticks_for_rows(rows, Positions{0U, 2U})};
    CHECK(ticks == (std::vector<bool>{true, false, true}));
    house::cli::toggle_positions(ticks, Positions{0U, 1U, 7U});
    CHECK(ticks == (std::vector<bool>{false, true, true}));
    CHECK(house::cli::ticked_items(rows, ticks) == (Positions{1U, 2U}));
}

TEST_CASE(a_group_is_ticked_unless_all_of_it_is_ticked) {
    const std::vector<Item> items{make_item("a", Group::kSafe, false), make_item("b", Group::kSafe, false),
                                  make_item("c", Group::kDeveloper, false)};
    const std::vector<Measurement> measurements{measured(1U), measured(2U), measured(3U)};
    const std::vector<ListRow> rows{house::cli::make_rows(items, measurements)};
    std::vector<bool> ticks{false, true, false};
    CHECK(house::cli::toggle_group(ticks, rows, Group::kSafe) == 2U);
    CHECK(ticks == (std::vector<bool>{true, true, false}));
    CHECK(house::cli::toggle_group(ticks, rows, Group::kSafe) == 2U);
    CHECK(ticks == (std::vector<bool>{false, false, false}));
    CHECK(house::cli::toggle_group(ticks, rows, Group::kPersonal) == 0U);
    CHECK(ticks == (std::vector<bool>{false, false, false}));
}

TEST_CASE(ticks_are_saved_as_the_difference_from_the_defaults) {
    const std::vector<Item> items{make_item("on_kept", Group::kSafe, true), make_item("on_off", Group::kSafe, true),
                                  make_item("off_kept", Group::kSafe, false), make_item("off_on", Group::kSafe, false)};
    const std::vector<Measurement> measurements{measured(1U), measured(2U), measured(3U), measured(4U)};
    const std::vector<ListRow> rows{house::cli::make_rows(items, measurements)};
    house::core::Settings settings{};
    settings.checked = {"on_kept", "elsewhere", "off_kept"};
    settings.unchecked = {"off_on", "gone"};
    house::cli::ticks_to_settings(rows, std::vector<bool>{true, false, false, true}, settings);
    CHECK(settings.checked == (std::vector<std::string>{"elsewhere", "off_on"}));
    CHECK(settings.unchecked == (std::vector<std::string>{"gone", "on_off"}));
}

TEST_CASE(the_list_shows_numbers_ticks_and_the_ticked_total) {
    const std::vector<Item> items{make_item("a", Group::kSafe, true), make_item("b", Group::kSafe, false),
                                  make_item("c", Group::kDeveloper, false)};
    const std::vector<Measurement> measurements{measured(2048U), measured(1024U), measured(0U)};
    const std::vector<ListRow> rows{house::cli::make_rows(items, measurements)};
    const std::string text{house::cli::render_list(rows, std::vector<bool>{true, false, false}, 0U)};
    CHECK(text.find("[x]") != std::string::npos);
    CHECK(text.find("[ ]") != std::string::npos);
    CHECK(text.find("safe") != std::string::npos);
    CHECK(text.find("developer") != std::string::npos);
    CHECK(text.find("1 of 3 ticked, 2.0 KiB.") != std::string::npos);
    CHECK(house::cli::render_list({}, {}, 0U) == "Nothing found.\n");
    CHECK(!house::cli::help_text().empty());
}
