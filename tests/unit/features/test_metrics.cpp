// The Prometheus exporter's logic: adding measurements up by group and file system, the history's figures, label
// escaping, and the exact text. Nothing here scans or writes a file.

#include <string>
#include <vector>

#include "core/model/measurement.hpp"
#include "core/store/history.hpp"
#include "features/metrics/metrics.hpp"
#include "test_framework.hpp"

namespace metrics = house::metrics;
using house::core::HistoryEntry;
using house::core::Measurement;
using house::core::MeasureState;

namespace {

[[nodiscard]] Measurement measured(const std::uint64_t bytes, const std::uint64_t files) {
    Measurement measurement{};
    measurement.state = MeasureState::kMeasured;
    measurement.bytes = bytes;
    measurement.files = files;
    return measurement;
}

[[nodiscard]] Measurement in_state(const MeasureState state) {
    Measurement measurement{};
    measurement.state = state;
    return measurement;
}

[[nodiscard]] HistoryEntry clean(const std::int64_t time, const std::uint64_t freed, const bool dry_run) {
    HistoryEntry entry{};
    entry.time = time;
    entry.freed_bytes = freed;
    entry.dry_run = dry_run;
    return entry;
}

}  // namespace

TEST_CASE(metrics_add_up_by_group_and_file_system) {
    metrics::Snapshot snapshot{};
    metrics::add_measurement(snapshot, "safe", "/home", measured(100U, 2U));
    metrics::add_measurement(snapshot, "safe", "/", measured(10U, 1U));
    metrics::add_measurement(snapshot, "safe", "/home", measured(50U, 1U));
    metrics::add_measurement(snapshot, "logs", "/", measured(7U, 1U));
    metrics::add_measurement(snapshot, "containers", "", measured(1000U, 3U));  // not on a file system
    metrics::add_measurement(snapshot, "safe", "/", measured(0U, 0U));          // measured, nothing in it
    metrics::add_measurement(snapshot, "safe", "/", in_state(MeasureState::kAbsent));
    metrics::add_measurement(snapshot, "system", "/", in_state(MeasureState::kUnavailable));
    metrics::add_measurement(snapshot, "system", "/", in_state(MeasureState::kFailed));
    metrics::add_measurement(snapshot, "system", "/", in_state(MeasureState::kCancelled));
    REQUIRE(snapshot.space.size() == 4U);  // sorted by group, then mount point
    CHECK(snapshot.space[0].group == "containers");
    CHECK(snapshot.space[0].mountpoint.empty());
    CHECK(snapshot.space[1].group == "logs");
    CHECK(snapshot.space[2].group == "safe");
    CHECK(snapshot.space[2].mountpoint == "/");
    CHECK(snapshot.space[2].bytes == 10U);
    CHECK(snapshot.space[2].items == 1U);
    CHECK(snapshot.space[3].mountpoint == "/home");
    CHECK(snapshot.space[3].bytes == 150U);
    CHECK(snapshot.space[3].items == 2U);
    CHECK(snapshot.unmeasured == 3U);
    // A partial measure counts: it is "at least" that much.
    Measurement partial{measured(5U, 1U)};
    partial.state = MeasureState::kPartial;
    metrics::add_measurement(snapshot, "logs", "/", partial);
    CHECK(snapshot.space[1].bytes == 12U);
}

TEST_CASE(metrics_history_leaves_dry_runs_out) {
    metrics::Snapshot snapshot{};
    CHECK(!snapshot.has_history);
    metrics::add_history(snapshot, {clean(100, 1000U, false), clean(300, 99999U, true), clean(200, 500U, false)});
    CHECK(snapshot.has_history);
    CHECK(snapshot.history_freed == 1500U);
    CHECK(snapshot.history_cleans == 2U);
    CHECK(snapshot.last_clean == 200);
    metrics::Snapshot empty{};
    metrics::add_history(empty, {});
    CHECK(empty.has_history);
    CHECK(empty.history_cleans == 0U);
}

TEST_CASE(metrics_escape_label_values) {
    CHECK(metrics::escape_label("/mnt/plain") == "/mnt/plain");
    CHECK(metrics::escape_label("a\"b\\c\nd") == "a\\\"b\\\\c\\nd");
}

TEST_CASE(metrics_render_the_text_format) {
    metrics::Snapshot snapshot{};
    metrics::add_measurement(snapshot, "safe", "/", measured(1234U, 3U));
    snapshot.unmeasured = 2U;
    snapshot.complete = true;
    snapshot.duration_ms = 3045U;
    snapshot.timestamp = 1796695316;
    snapshot.version = "0.1.0";
    metrics::add_history(snapshot, {clean(1796600000, 4096U, false)});
    const std::string text{metrics::render(snapshot)};
    CHECK(text.find("# TYPE housewerk_reclaimable_bytes gauge\n"
                    "housewerk_reclaimable_bytes{group=\"safe\",mountpoint=\"/\"} 1234\n") != std::string::npos);
    CHECK(text.find("housewerk_reclaimable_items{group=\"safe\",mountpoint=\"/\"} 1\n") != std::string::npos);
    CHECK(text.find("\nhousewerk_scan_unmeasured_items 2\n") != std::string::npos);
    CHECK(text.find("\nhousewerk_scan_complete 1\n") != std::string::npos);
    CHECK(text.find("\nhousewerk_scan_duration_seconds 3.045\n") != std::string::npos);
    CHECK(text.find("\nhousewerk_scan_timestamp_seconds 1796695316\n") != std::string::npos);
    CHECK(text.find("\nhousewerk_history_freed_bytes 4096\n") != std::string::npos);
    CHECK(text.find("\nhousewerk_history_cleans 1\n") != std::string::npos);
    CHECK(text.find("\nhousewerk_last_clean_timestamp_seconds 1796600000\n") != std::string::npos);
    CHECK(text.find("\nhousewerk_info{version=\"0.1.0\"} 1\n") != std::string::npos);
    CHECK(text.find("_total") == std::string::npos);  // no counters: the history's figures can go down
    CHECK(text.back() == '\n');
    // Every sample has its HELP and TYPE before it.
    std::size_t helps{0U};
    std::size_t types{0U};
    for (std::size_t at{text.find("# HELP ")}; at != std::string::npos; at = text.find("# HELP ", at + 1U)) {
        ++helps;
    }
    for (std::size_t at{text.find("# TYPE ")}; at != std::string::npos; at = text.find("# TYPE ", at + 1U)) {
        ++types;
    }
    CHECK(helps == 10U);
    CHECK(types == 10U);

    // Without a history (it could not be read), its metrics are left out; a short duration keeps three decimals.
    metrics::Snapshot bare{};
    bare.duration_ms = 7U;
    bare.complete = false;
    const std::string short_text{metrics::render(bare)};
    CHECK(short_text.find("housewerk_history") == std::string::npos);
    CHECK(short_text.find("housewerk_reclaimable_bytes{") == std::string::npos);  // nothing to clean: no series
    CHECK(short_text.find("\nhousewerk_scan_duration_seconds 0.007\n") != std::string::npos);
    CHECK(short_text.find("\nhousewerk_scan_complete 0\n") != std::string::npos);
}
