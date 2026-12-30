// The cleaner list's view: filters, groups, sorting, totals and group ticks.

#include <string>
#include <vector>

#include "core/model/item_builder.hpp"
#include "gui/cleaner_view.hpp"
#include "test_framework.hpp"

using house::core::Group;
using house::gui::Row;
using house::gui::SortBy;
using house::gui::ViewFilter;
using house::gui::ViewGroup;

namespace {

[[nodiscard]] Row row(const std::string& id, const std::string& name, const Group group, const std::uint64_t bytes,
                      const std::string& tag = {}) {
    house::core::ItemBuilder builder{id, name, group};
    builder.action(group == Group::kReference ? "none" : "delete").description("About " + name);
    if (!tag.empty()) {
        builder.tag(tag);
    }
    Row result{builder.take(), house::core::Measurement{}, false};
    result.measurement.state = house::core::MeasureState::kMeasured;
    result.measurement.bytes = bytes;
    return result;
}

}  // namespace

TEST_CASE(view_groups_rows_by_tier_with_totals) {
    std::vector<Row> rows{row("a.firefox", "Firefox cache", Group::kSafe, 300U, "browser"),
                          row("b.maven", "Maven repository", Group::kDeveloper, 500U),
                          row("c.chrome", "Chrome cache", Group::kSafe, 100U, "browser"),
                          row("d.empty", "Empty", Group::kSafe, 0U), row("e.swap", "Swap", Group::kReference, 900U)};
    rows[1].measurement.state = house::core::MeasureState::kAbsent;
    rows[2].ticked = true;
    const std::vector<ViewGroup> view{house::gui::build_view(rows, ViewFilter{})};
    REQUIRE(view.size() == 2U);  // developer's only row is absent; the empty row is hidden
    CHECK(view[0].group == Group::kSafe);
    CHECK(view[0].rows == (std::vector<std::size_t>{0U, 2U}));
    CHECK(view[0].bytes == 400U);
    CHECK(view[0].ticked == 1U);
    CHECK(view[1].group == Group::kReference);

    ViewFilter show_empty{};
    show_empty.hide_empty = false;
    CHECK(house::gui::build_view(rows, show_empty)[0].rows.size() == 3U);
}

TEST_CASE(view_filters_by_group_tag_and_search) {
    const std::vector<Row> rows{row("a.firefox", "Firefox cache", Group::kSafe, 300U, "browser"),
                                row("b.pip", "pip download cache", Group::kSafe, 50U),
                                row("c.journal", "Journal", Group::kSystem, 70U)};
    ViewFilter tag{};
    tag.tag = "browser";
    const std::vector<ViewGroup> browsers{house::gui::build_view(rows, tag)};
    REQUIRE(browsers.size() == 1U);
    CHECK(browsers[0].rows == (std::vector<std::size_t>{0U}));

    ViewFilter search{};
    search.search = "PIP";
    CHECK(house::gui::build_view(rows, search)[0].rows == (std::vector<std::size_t>{1U}));
    search.search = "about journal";  // descriptions count too
    CHECK(house::gui::build_view(rows, search)[0].group == Group::kSystem);

    ViewFilter groups{};
    groups.groups = {Group::kSystem};
    CHECK(house::gui::build_view(rows, groups).size() == 1U);
    CHECK(house::gui::all_tags(rows) == (std::vector<std::string>{"browser"}));
}

TEST_CASE(view_sorts_within_groups_and_ticks_whole_groups) {
    std::vector<Row> rows{row("a.b", "Bravo", Group::kSafe, 10U), row("c.d", "alpha", Group::kSafe, 30U),
                          row("e.f", "Charlie", Group::kSafe, 20U), row("g.h", "Ref", Group::kReference, 5U)};
    ViewFilter by_name{};
    by_name.sort = SortBy::kName;
    CHECK(house::gui::build_view(rows, by_name)[0].rows == (std::vector<std::size_t>{1U, 0U, 2U}));
    ViewFilter by_size{};
    by_size.sort = SortBy::kSize;
    by_size.descending = true;
    const std::vector<ViewGroup> view{house::gui::build_view(rows, by_size)};
    CHECK(view[0].rows == (std::vector<std::size_t>{1U, 2U, 0U}));

    house::gui::tick_group(rows, view[0], true);
    CHECK(rows[0].ticked);
    CHECK(rows[2].ticked);
    house::gui::tick_group(rows, view[1], true);  // reference rows are never ticked
    CHECK(!rows[3].ticked);
}
