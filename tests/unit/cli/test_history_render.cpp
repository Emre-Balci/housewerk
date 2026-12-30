#include <string>
#include <vector>

#include "cli/history_render.hpp"
#include "core/store/history.hpp"
#include "test_framework.hpp"

using house::cli::newest_first;
using house::cli::parse_last;
using house::cli::render_history_json;
using house::cli::render_history_text;
using house::core::HistoryEntry;
using house::core::HistoryItem;
using house::core::Outcome;

namespace {

[[nodiscard]] HistoryEntry entry(const std::int64_t time, const std::string& plan, const bool dry_run) {
    HistoryEntry made{};
    made.time = time;
    made.plan_id = plan;
    made.user = "ana";
    made.dry_run = dry_run;
    made.freed_bytes = 1536U;
    made.items.push_back(HistoryItem{"user.cache.a", Outcome::kCleaned, 10U, 1U, 0U});
    made.items.push_back(HistoryItem{"user.cache.b", Outcome::kFailed, 0U, 0U, 1U});
    made.items.push_back(HistoryItem{"user.cache.c", Outcome::kPartial, 5U, 1U, 1U});
    return made;
}

}  // namespace

TEST_CASE(parse_last_accepts_plain_positive_numbers) {
    std::size_t count{0U};
    CHECK(parse_last("1", count));
    CHECK(count == 1U);
    CHECK(parse_last("20", count));
    CHECK(count == 20U);
    CHECK(parse_last("100000", count));
    CHECK(count == 100000U);
}

TEST_CASE(parse_last_refuses_everything_else) {
    std::size_t count{7U};
    CHECK(!parse_last("", count));
    CHECK(!parse_last("0", count));
    CHECK(!parse_last("-3", count));
    CHECK(!parse_last("+3", count));
    CHECK(!parse_last("3x", count));
    CHECK(!parse_last("100001", count));
    CHECK(!parse_last("99999999999999999999", count));
}

TEST_CASE(newest_first_reverses_and_cuts) {
    const std::vector<HistoryEntry> entries{entry(1, "aaaa", false), entry(2, "bbbb", false), entry(3, "cccc", false)};
    const std::vector<HistoryEntry> two{newest_first(entries, 2U)};
    CHECK(two.size() == 2U);
    CHECK(two[0U].plan_id == "cccc");
    CHECK(two[1U].plan_id == "bbbb");
    CHECK(newest_first(entries, 50U).size() == 3U);
    CHECK(newest_first({}, 5U).empty());
}

TEST_CASE(history_text_says_so_when_empty) {
    CHECK(render_history_text({}, 0U) == "No history yet.\n");
}

TEST_CASE(history_text_has_a_row_per_entry) {
    const std::string text{render_history_text({entry(0, "0123456789abcdef", true)}, 0U)};
    CHECK(text.find("Date (UTC)") != std::string::npos);
    CHECK(text.find("1970-01-01T00:00:00Z") != std::string::npos);
    CHECK(text.find("01234567 ") != std::string::npos);
    CHECK(text.find("89abcdef") == std::string::npos);
    CHECK(text.find("yes") != std::string::npos);
    CHECK(text.find("1.5 KiB") != std::string::npos);
}

TEST_CASE(history_json_holds_the_entries_as_stored) {
    const HistoryEntry first{entry(5, "aaaa", false)};
    const std::string json{render_history_json({first})};
    CHECK(json == "{\"schema\": 1, \"entries\": [" + house::core::serialize_history_entry(first) + "]}");
    CHECK(render_history_json({}) == "{\"schema\": 1, \"entries\": []}");
}
