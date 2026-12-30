/// @file history_rows.hpp
/// @brief The history of cleans as rows and totals for the History panel, and how its file is found and read.
///        No front-end code.

#ifndef HOUSE_FEATURES_HISTORY_HISTORY_ROWS_HPP
#define HOUSE_FEATURES_HISTORY_HISTORY_ROWS_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/store/history.hpp"

namespace house::history {

/// The window of "the last 30 days" in the totals.
inline constexpr std::int64_t kRecentSeconds{static_cast<std::int64_t>(30) * 24 * 3600};

struct HistoryTotals final {
    std::uint64_t freed_bytes{0U};  ///< all real cleans
    std::uint64_t cleans{0U};       ///< real cleans, not dry runs
    std::uint64_t dry_runs{0U};
    std::uint64_t recent_freed_bytes{0U};  ///< real cleans in the last 30 days
    std::uint64_t recent_cleans{0U};
};

struct HistoryRow final {
    std::string time;   ///< "2026-12-12 03:30 UTC"
    std::string what;   ///< "3 items: Browser caches, Thumbnails, ..." (the first few ids)
    std::string freed;  ///< "1.5 GiB"; for a dry run what it would free
    std::string marks;  ///< "dry run", "scheduled", "needs attention"; empty for a plain clean
    std::uint64_t errors{0U};
    std::size_t entry{0U};  ///< index in the entries given to make_rows()
};

/// @return the totals of @p entries; @p now is the current time (core::wall_now()). Dry runs free nothing.
[[nodiscard]] HistoryTotals compute_totals(const std::vector<core::HistoryEntry>& entries, std::int64_t now);

/// @return one row per entry, newest first (@p entries are oldest first, as History::read() gives them).
[[nodiscard]] std::vector<HistoryRow> make_rows(const std::vector<core::HistoryEntry>& entries);

/// @return the lines of the items of @p entry, as shown when its row is selected: "id: outcome, 1.5 MiB, 12 files,
///         2 errors".
[[nodiscard]] std::vector<std::string> item_lines(const core::HistoryEntry& entry);

/// @return the totals as one sentence: "Freed 3.0 GiB in 12 cleans (1.0 GiB in 4 in the last 30 days); 2 dry runs."
[[nodiscard]] std::string totals_line(const HistoryTotals& totals);

struct HistoryLoad final {
    bool done{false};
    bool ok{true};
    std::string message;  ///< what went wrong, or a note ("2 lines could not be read")
    std::string file;
    std::vector<core::HistoryEntry> entries;  ///< oldest first
    std::int64_t now{0};                      ///< the time of the load
};

/// Reads the history in @p file; kept apart from the thread so a test reads a file in its own folder.
[[nodiscard]] HistoryLoad load_history(const std::string& file, std::int64_t now);

/// @return the history file of the account this process runs as (as the engine would), empty when it cannot be
///         told. Reads /etc/passwd: call it on a worker.
[[nodiscard]] std::string own_history_file();

}  // namespace house::history

#endif  // HOUSE_FEATURES_HISTORY_HISTORY_ROWS_HPP
