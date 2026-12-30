#include "cli/history_render.hpp"

#include <algorithm>

#include "cli/format.hpp"
#include "core/clock.hpp"
#include "core/text.hpp"

namespace house::cli {

using core::tr;

namespace {

constexpr std::size_t kPlanPrefixLength{8U};

[[nodiscard]] std::size_t count_outcomes(const core::HistoryEntry& entry, const bool attention) {
    std::size_t count{0U};
    for (const core::HistoryItem& item : entry.items) {
        if (attention ? core::outcome_needs_attention(item.outcome) : (item.outcome == core::Outcome::kCleaned)) {
            ++count;
        }
    }
    return count;
}

}  // namespace

bool parse_last(const std::string_view text, std::size_t& count) {
    if (text.empty() || (text.size() > 6U)) {
        return false;
    }
    std::size_t value{0U};
    for (const char c : text) {
        if ((c < '0') || (c > '9')) {
            return false;
        }
        value = (value * 10U) + static_cast<std::size_t>(c - '0');
    }
    if ((value == 0U) || (value > kMaxHistoryCount)) {
        return false;
    }
    count = value;
    return true;
}

std::vector<core::HistoryEntry> newest_first(const std::vector<core::HistoryEntry>& entries, const std::size_t count) {
    const std::size_t shown{std::min(count, entries.size())};
    std::vector<core::HistoryEntry> result{};
    result.reserve(shown);
    for (std::size_t index{0U}; index < shown; ++index) {
        result.push_back(entries[entries.size() - 1U - index]);
    }
    return result;
}

std::string render_history_text(const std::vector<core::HistoryEntry>& entries, const std::uint32_t width) {
    if (entries.empty()) {
        return std::string{tr("No history yet.")} + "\n";
    }
    Table table{};
    table.column(std::string{tr("Date (UTC)")}, Align::kLeft);
    table.column(std::string{tr("Plan")}, Align::kLeft);
    table.column(std::string{tr("Dry run")}, Align::kLeft);
    table.column(std::string{tr("Freed")}, Align::kRight);
    table.column(std::string{tr("Cleaned")}, Align::kRight);
    table.column(std::string{tr("Attention")}, Align::kRight);
    for (const core::HistoryEntry& entry : entries) {
        table.row({core::format_utc(entry.time), entry.plan_id.substr(0U, kPlanPrefixLength),
                   std::string{entry.dry_run ? tr("yes") : tr("no")}, format_bytes(entry.freed_bytes),
                   std::to_string(count_outcomes(entry, false)), std::to_string(count_outcomes(entry, true))});
    }
    return table.render(width);
}

std::string render_history_json(const std::vector<core::HistoryEntry>& entries) {
    std::string text{R"({"schema": 1, "entries": [)"};
    bool first{true};
    bool complete{true};
    for (const core::HistoryEntry& entry : entries) {
        const std::string line{core::serialize_history_entry(entry)};
        if (line.empty()) {
            complete = false;
            break;
        }
        if (!first) {
            text += ", ";
        }
        first = false;
        text += line;
    }
    text += "]}";
    return complete ? text : std::string{};
}

}  // namespace house::cli
