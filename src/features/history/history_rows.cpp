#include "features/history/history_rows.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

#include "core/clock.hpp"
#include "core/format.hpp"
#include "core/store/locations.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"
#include "platform/system_roots.hpp"
#include "platform/users.hpp"

namespace house::history {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kNamedItems{3U};

[[nodiscard]] std::uint64_t error_count(const core::HistoryEntry& entry) {
    std::uint64_t errors{0U};
    for (const core::HistoryItem& item : entry.items) {
        errors += item.errors;
    }
    return errors;
}

[[nodiscard]] bool needs_attention(const core::HistoryEntry& entry) {
    return std::any_of(entry.items.begin(), entry.items.end(),
                       [](const core::HistoryItem& item) { return core::outcome_needs_attention(item.outcome); });
}

/// "1 item" or "3 items": @p one and @p many are the two patterns, each with {0} for the number.
[[nodiscard]] std::string plural(const std::uint64_t count, const std::string_view one, const std::string_view many) {
    return fill((count == 1U) ? one : many, {std::to_string(count)});
}

[[nodiscard]] std::string what_of(const core::HistoryEntry& entry) {
    if (entry.items.empty()) {
        return std::string{tr("no items")};
    }
    std::string text{plural(entry.items.size(), tr("{0} item"), tr("{0} items")) + ": "};
    for (std::size_t index{0U}; (index < entry.items.size()) && (index < kNamedItems); ++index) {
        text += (index == 0U) ? "" : ", ";
        text += entry.items[index].id;
    }
    if (entry.items.size() > kNamedItems) {
        text += ", ...";
    }
    return text;
}

[[nodiscard]] std::string marks_of(const core::HistoryEntry& entry) {
    std::string marks{};
    const auto add = [&marks](const std::string_view mark) {
        marks += marks.empty() ? "" : ", ";
        marks += mark;
    };
    if (entry.dry_run) {
        add(tr("dry run"));
    }
    if (entry.scheduled) {
        add(tr("scheduled"));
    }
    if (needs_attention(entry)) {
        add(tr("needs attention"));
    }
    return marks;
}

}  // namespace

HistoryTotals compute_totals(const std::vector<core::HistoryEntry>& entries, const std::int64_t now) {
    HistoryTotals totals{};
    for (const core::HistoryEntry& entry : entries) {
        if (entry.dry_run) {
            ++totals.dry_runs;
            continue;
        }
        ++totals.cleans;
        totals.freed_bytes += entry.freed_bytes;
        if ((entry.time <= now) && ((now - entry.time) <= kRecentSeconds)) {
            ++totals.recent_cleans;
            totals.recent_freed_bytes += entry.freed_bytes;
        }
    }
    return totals;
}

std::vector<HistoryRow> make_rows(const std::vector<core::HistoryEntry>& entries) {
    std::vector<HistoryRow> rows{};
    rows.reserve(entries.size());
    for (std::size_t index{entries.size()}; index > 0U; --index) {
        const core::HistoryEntry& entry{entries[index - 1U]};
        HistoryRow row{};
        row.time = core::format_utc(entry.time);
        row.what = what_of(entry);
        row.freed = core::format_bytes(entry.freed_bytes);
        row.marks = marks_of(entry);
        row.errors = error_count(entry);
        row.entry = index - 1U;
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<std::string> item_lines(const core::HistoryEntry& entry) {
    std::vector<std::string> lines{};
    lines.reserve(entry.items.size());
    for (const core::HistoryItem& item : entry.items) {
        std::string line{item.id + ": " + std::string{core::outcome_name(item.outcome)} + ", " +
                         core::format_bytes(item.removed_bytes) + ", " +
                         plural(item.files, tr("{0} file"), tr("{0} files"))};
        if (item.errors > 0U) {
            line += ", " + plural(item.errors, tr("{0} error"), tr("{0} errors"));
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

std::string totals_line(const HistoryTotals& totals) {
    std::string line{
        fill(tr("Freed {0} in {1} ({2} in {3} in the last 30 days)"),
             {core::format_bytes(totals.freed_bytes), plural(totals.cleans, tr("{0} clean"), tr("{0} cleans")),
              core::format_bytes(totals.recent_freed_bytes), std::to_string(totals.recent_cleans)})};
    if (totals.dry_runs > 0U) {
        line += "; " + fill(tr("{0} not counted"), {plural(totals.dry_runs, tr("{0} dry run"), tr("{0} dry runs"))});
    }
    line += ".";
    return line;
}

HistoryLoad load_history(const std::string& file, const std::int64_t now) {
    HistoryLoad load{};
    load.done = true;
    load.file = file;
    load.now = now;
    if (file.empty()) {
        load.ok = false;
        load.message = std::string{tr("The history file of this account could not be found.")};
        return load;
    }
    const core::History history{file};
    std::uint64_t skipped{0U};
    const Expected<std::vector<core::HistoryEntry>> read{history.read(&skipped)};
    if (!read.has_value()) {
        load.ok = false;
        load.message = fill(tr("The history ({0}) cannot be read."), {file});
        return load;
    }
    load.entries = read.value();
    if (skipped > 0U) {
        load.message = fill((skipped == 1U) ? tr("{0} line of the history could not be read and is left out.")
                                            : tr("{0} lines of the history could not be read and are left out."),
                            {std::to_string(skipped)});
    }
    return load;
}

std::string own_history_file() {
    const platform::SystemRoots roots{};
    const Expected<std::vector<platform::Account>> accounts{platform::read_accounts(roots)};
    if (!accounts.has_value()) {
        return std::string{};
    }
    const platform::Identity identity{platform::current_identity()};
    const platform::Account* account{platform::find_account(accounts.value(), identity.effective_uid)};
    if (account == nullptr) {
        return std::string{};
    }
    const Expected<platform::UserEnvironment> environment{platform::make_user_environment(
        account->name, account->home, platform::process_variables(), std::string_view{})};
    if (!environment.has_value()) {
        return std::string{};
    }
    return core::user_locations(environment.value()).history_file;
}

}  // namespace house::history
