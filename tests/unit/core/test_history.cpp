#include <sys/stat.h>

#include <cstdint>
#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/model/result.hpp"
#include "core/store/atomic_file.hpp"
#include "core/store/history.hpp"
#include "store_fixture.hpp"
#include "takt/core/status.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::History;
using house::core::HistoryEntry;
using house::core::HistoryItem;
using house::core::Outcome;
using house::core::parse_history_entry;
using house::core::parse_outcome;
using house::core::serialize_history_entry;

namespace {

[[nodiscard]] HistoryEntry entry_number(const std::int64_t number) {
    HistoryEntry entry{};
    entry.time = 1796695316 + number;
    entry.plan_id = "plan-" + std::to_string(number);
    entry.user = "ann";
    entry.freed_bytes = 4096U * static_cast<std::uint64_t>(number);
    entry.removed_bytes = 8192U;
    HistoryItem item{};
    item.id = "user.cache.thumbnails";
    item.outcome = Outcome::kCleaned;
    item.removed_bytes = 8192U;
    item.files = 3U;
    entry.items.push_back(item);
    return entry;
}

}  // namespace

TEST_CASE(outcome_names_parse_back) {
    for (const Outcome outcome : {Outcome::kCleaned, Outcome::kPartial, Outcome::kNothingToDo, Outcome::kSkipped,
                                  Outcome::kFailed, Outcome::kCancelled, Outcome::kDryRun}) {
        Outcome parsed{Outcome::kCleaned};
        if (outcome == Outcome::kCleaned) {
            parsed = Outcome::kFailed;
        }
        CHECK(parse_outcome(house::core::outcome_name(outcome), parsed));
        CHECK(parsed == outcome);
    }
    Outcome untouched{Outcome::kPartial};
    CHECK(!parse_outcome("exploded", untouched));
    CHECK(!parse_outcome("", untouched));
    CHECK(untouched == Outcome::kPartial);
}

TEST_CASE(history_entry_round_trip) {
    HistoryEntry entry{entry_number(5)};
    entry.dry_run = true;
    entry.scheduled = true;
    entry.user = "ann \"the\" admin\\\n";
    HistoryItem failed{};
    failed.id = "system.apt.cache";
    failed.outcome = Outcome::kPartial;
    failed.errors = 2U;
    failed.files = 18446744073709551615ULL;
    entry.items.push_back(failed);

    const std::string line{serialize_history_entry(entry)};
    CHECK(line.find('\n') == std::string::npos);
    const auto parsed{parse_history_entry(line)};
    REQUIRE(parsed.has_value());
    const HistoryEntry& read{parsed.value()};
    CHECK(read.time == entry.time);
    CHECK(read.plan_id == entry.plan_id);
    CHECK(read.user == entry.user);
    CHECK(read.dry_run);
    CHECK(read.scheduled);
    CHECK(read.freed_bytes == entry.freed_bytes);
    CHECK(read.removed_bytes == 8192U);
    REQUIRE(read.items.size() == 2U);
    CHECK(read.items[0].id == "user.cache.thumbnails");
    CHECK(read.items[0].outcome == Outcome::kCleaned);
    CHECK(read.items[1].outcome == Outcome::kPartial);
    CHECK(read.items[1].errors == 2U);
    CHECK(read.items[1].files == 18446744073709551615ULL);
}

TEST_CASE(history_entry_with_negative_time_and_no_items) {
    HistoryEntry entry{};
    entry.time = -5;
    const auto parsed{parse_history_entry(serialize_history_entry(entry))};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().time == -5);
    CHECK(parsed.value().items.empty());
}

TEST_CASE(history_parse_skips_unknown_keys_and_refuses_bad_lines) {
    CHECK(parse_history_entry(R"({"time": 7, "extra": [1, {"a": 2}], "user": "bob"})").has_value());
    CHECK(parse_history_entry(R"({"time": "7"})").status() == takt::Status::kInvalidArgument);
    CHECK(parse_history_entry(R"({"items": [{"id": "x", "outcome": "exploded"}]})").status() ==
          takt::Status::kInvalidArgument);
    CHECK(parse_history_entry(R"({"time": 7)").status() == takt::Status::kInvalidArgument);
    CHECK(parse_history_entry("").status() == takt::Status::kInvalidArgument);
    CHECK(parse_history_entry("[1]").status() == takt::Status::kInvalidArgument);
}

TEST_CASE(make_history_entry_copies_the_summary) {
    const house::core::ScopedFixedWallClock clock{1796695316};
    house::core::Summary summary{};
    summary.freed_bytes = 100U;
    summary.removed_bytes = 120U;
    summary.dry_run = true;
    house::core::ItemResult result{};
    result.item_id = "user.trash";
    result.outcome = Outcome::kDryRun;
    result.removed_bytes = 120U;
    result.files = 4U;
    result.errors = 1U;
    result.message = "not kept";
    summary.items.push_back(result);
    const HistoryEntry entry{house::core::make_history_entry(summary, "p1", "root", false)};
    CHECK(entry.time == 1796695316);
    CHECK(entry.plan_id == "p1");
    CHECK(entry.user == "root");
    CHECK(entry.dry_run);
    CHECK(!entry.scheduled);
    CHECK(entry.freed_bytes == 100U);
    CHECK(entry.removed_bytes == 120U);
    REQUIRE(entry.items.size() == 1U);
    CHECK(entry.items[0].id == "user.trash");
    CHECK(entry.items[0].outcome == Outcome::kDryRun);
    CHECK(entry.items[0].files == 4U);
    CHECK(entry.items[0].errors == 1U);
}

TEST_CASE(history_missing_file_reads_as_empty) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const History history{folder.path() + "/state/history.jsonl"};
    const auto entries{history.read()};
    REQUIRE(entries.has_value());
    CHECK(entries.value().empty());
}

TEST_CASE(history_append_and_read) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/state/housewerk/history.jsonl"};
    History history{path};
    for (std::int64_t number{1}; number <= 3; ++number) {
        CHECK(history.append(entry_number(number)) == takt::Status::kOk);
    }
    const auto entries{history.read()};
    REQUIRE(entries.has_value());
    REQUIRE(entries.value().size() == 3U);
    CHECK(entries.value()[0].plan_id == "plan-1");
    CHECK(entries.value()[2].plan_id == "plan-3");
    struct stat info{};
    REQUIRE(::stat(path.c_str(), &info) == 0);
    CHECK((info.st_mode & 07777U) == 0600U);
}

TEST_CASE(history_keeps_only_the_newest_entries) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/history.jsonl"};
    History history{path, 5U};
    for (std::int64_t number{1}; number <= 12; ++number) {
        CHECK(history.append(entry_number(number)) == takt::Status::kOk);
    }
    const auto entries{history.read()};
    REQUIRE(entries.has_value());
    REQUIRE(entries.value().size() == 5U);
    CHECK(entries.value()[0].plan_id == "plan-8");
    CHECK(entries.value()[4].plan_id == "plan-12");
    const auto text{house::core::read_small_file(path, 1U << 20U)};
    REQUIRE(text.has_value());
    CHECK(store_test::count_char(text.value(), '\n') == 5U);
    // No temporary file is left behind.
    CHECK(folder.list().size() == 1U);
}

TEST_CASE(history_skips_malformed_lines_and_counts_them) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/history.jsonl"};
    {
        History history{path};
        REQUIRE(history.append(entry_number(1)) == takt::Status::kOk);
    }
    // A line cut by a crash, with no newline at the end.
    std::string text{house::core::read_small_file(path, 1U << 20U).take()};
    text += R"({"time": 99, "plan_id": "cut)";
    REQUIRE(store_test::write_text(path, text));
    History history{path};
    REQUIRE(history.append(entry_number(2)) == takt::Status::kOk);
    REQUIRE(store_test::write_text(path, house::core::read_small_file(path, 1U << 20U).take() + "garbage\n\n"));
    REQUIRE(history.append(entry_number(3)) == takt::Status::kOk);

    std::uint64_t skipped{0U};
    const auto entries{history.read(&skipped)};
    REQUIRE(entries.has_value());
    CHECK(skipped == 2U);
    REQUIRE(entries.value().size() == 3U);
    CHECK(entries.value()[0].plan_id == "plan-1");
    CHECK(entries.value()[1].plan_id == "plan-2");
    CHECK(entries.value()[2].plan_id == "plan-3");
}

TEST_CASE(history_replaces_a_file_that_is_too_large) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/history.jsonl"};
    const std::string big(History::kMaxFileBytes + 10U, 'x');
    REQUIRE(store_test::write_text(path, big));
    History history{path};
    CHECK(history.read().status() == takt::Status::kResourceLimit);
    CHECK(history.append(entry_number(1)) == takt::Status::kOk);
    const auto entries{history.read()};
    REQUIRE(entries.has_value());
    CHECK(entries.value().size() == 1U);
}
