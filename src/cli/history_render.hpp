/// @file history_render.hpp
/// @brief `housewerk history`: the options and the text and JSON of the entries. Pure functions.

#ifndef HOUSE_CLI_HISTORY_RENDER_HPP
#define HOUSE_CLI_HISTORY_RENDER_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/store/history.hpp"

namespace house::cli {

/// How many entries `history` shows when --last is not given.
inline constexpr std::size_t kDefaultHistoryCount{20U};
/// The most --last accepts.
inline constexpr std::size_t kMaxHistoryCount{100000U};

/// Reads the value of --last: a decimal number from 1 to kMaxHistoryCount, digits only.
/// @return false for anything else (empty, a sign, letters, zero, too large); @p count is then unspecified.
[[nodiscard]] bool parse_last(std::string_view text, std::size_t& count);

/// @return the newest @p count of @p entries (oldest first, as History::read() gives them), newest first.
[[nodiscard]] std::vector<core::HistoryEntry> newest_first(const std::vector<core::HistoryEntry>& entries,
                                                           std::size_t count);

/// @return a table of @p entries in the order given: date (UTC), the first 8 characters of the plan id, whether it
///         was a dry run, the space freed, the items cleaned and the items needing attention. "No history yet." for
///         none. @p width 0: no limit.
[[nodiscard]] std::string render_history_text(const std::vector<core::HistoryEntry>& entries, std::uint32_t width);

/// @return `{"schema": 1, "entries": [...]}` with each entry as stored (serialize_history_entry), in the order given;
///         empty when it cannot be written.
[[nodiscard]] std::string render_history_json(const std::vector<core::HistoryEntry>& entries);

}  // namespace house::cli

#endif  // HOUSE_CLI_HISTORY_RENDER_HPP
