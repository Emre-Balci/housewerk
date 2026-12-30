// The History panel's logic: totals, rows, the item lines and reading a history file in the test's own folder.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "core/store/history.hpp"
#include "features/history/history_job.hpp"
#include "features/history/history_rows.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace history = house::history;
namespace core = house::core;

namespace {

constexpr std::int64_t kNow{1'800'000'000};
constexpr std::int64_t kDay{86'400};

[[nodiscard]] core::HistoryEntry entry_of(const std::int64_t time, const std::uint64_t freed, const bool dry_run,
                                          const bool scheduled, const std::string& plan) {
    core::HistoryEntry entry{};
    entry.time = time;
    entry.plan_id = plan;
    entry.user = "tester";
    entry.dry_run = dry_run;
    entry.scheduled = scheduled;
    entry.freed_bytes = freed;
    core::HistoryItem item{};
    item.id = "browser.caches";
    item.outcome = dry_run ? core::Outcome::kDryRun : core::Outcome::kCleaned;
    item.removed_bytes = freed;
    item.files = 3U;
    entry.items.push_back(item);
    return entry;
}

}  // namespace

TEST_CASE(history_totals_count_real_cleans_and_the_last_30_days) {
    std::vector<core::HistoryEntry> entries{};
    entries.push_back(entry_of(kNow - (40 * kDay), 1000U, false, false, "a"));
    entries.push_back(entry_of(kNow - (10 * kDay), 2000U, false, true, "b"));
    entries.push_back(entry_of(kNow - kDay, 5000U, true, false, "c"));
    const history::HistoryTotals totals{history::compute_totals(entries, kNow)};
    CHECK(totals.cleans == 2U);
    CHECK(totals.dry_runs == 1U);
    CHECK(totals.freed_bytes == 3000U);
    CHECK(totals.recent_cleans == 1U);
    CHECK(totals.recent_freed_bytes == 2000U);
    CHECK(history::totals_line(totals).find("2 cleans") != std::string::npos);
    CHECK(history::totals_line(totals).find("1 dry run not counted") != std::string::npos);
    const history::HistoryTotals none{history::compute_totals({}, kNow)};
    CHECK(none.cleans == 0U);
}

TEST_CASE(history_rows_are_newest_first_with_marks) {
    std::vector<core::HistoryEntry> entries{};
    entries.push_back(entry_of(kNow - kDay, 2048U, false, true, "old"));
    core::HistoryEntry last{entry_of(kNow, 4096U, true, false, "new")};
    core::HistoryItem failed{};
    failed.id = "logs";
    failed.outcome = core::Outcome::kPartial;
    failed.errors = 2U;
    last.items.push_back(failed);
    entries.push_back(last);
    const std::vector<history::HistoryRow> rows{history::make_rows(entries)};
    REQUIRE(rows.size() == 2U);
    CHECK(rows[0].entry == 1U);
    CHECK(rows[0].marks == "dry run, needs attention");
    CHECK(rows[0].errors == 2U);
    CHECK(rows[0].freed == "4.0 KiB");
    CHECK(rows[0].what == "2 items: browser.caches, logs");
    CHECK(rows[1].entry == 0U);
    CHECK(rows[1].marks == "scheduled");
    CHECK(rows[1].what == "1 item: browser.caches");
    const std::vector<std::string> lines{history::item_lines(last)};
    REQUIRE(lines.size() == 2U);
    CHECK(lines[0] == "browser.caches: dry-run, 4.0 KiB, 3 files");
    CHECK(lines[1].find("2 errors") != std::string::npos);
}

TEST_CASE(history_loads_a_file_and_reports_what_it_cannot_read) {
    const test::TempDirectory folder{};
    const std::string file{folder.path() + "/history.jsonl"};
    const history::HistoryLoad missing{history::load_history(file, kNow)};
    CHECK(missing.done);
    CHECK(missing.ok);
    CHECK(missing.entries.empty());
    const history::HistoryLoad unnamed{history::load_history("", kNow)};
    CHECK(!unnamed.ok);

    core::History store{file};
    CHECK(takt::is_ok(store.append(entry_of(kNow - kDay, 100U, false, false, "one"))));
    CHECK(takt::is_ok(store.append(entry_of(kNow, 200U, false, true, "two"))));
    const history::HistoryLoad load{history::load_history(file, kNow)};
    CHECK(load.ok);
    REQUIRE(load.entries.size() == 2U);
    CHECK(load.entries[1].plan_id == "two");
    CHECK(load.message.empty());

    std::FILE* raw{std::fopen(file.c_str(), "a")};
    REQUIRE(raw != nullptr);
    static_cast<void>(std::fputs("not json\n", raw));
    static_cast<void>(std::fclose(raw));
    const history::HistoryLoad skipped{history::load_history(file, kNow)};
    CHECK(skipped.entries.size() == 2U);
    CHECK(skipped.message == "1 line of the history could not be read and is left out.");

    // The same through the thread the window uses.
    history::HistoryJob job{[&file]() { return std::string{file}; }};
    CHECK(job.refresh());
    for (std::uint32_t wait{0U}; (wait < 5000U) && (job.finished() == 0U); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds{2});
    }
    CHECK(job.finished() == 1U);
    CHECK(!job.busy());
    CHECK(job.result().entries.size() == 2U);
}
