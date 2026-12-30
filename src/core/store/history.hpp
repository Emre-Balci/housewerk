/// @file history.hpp
/// @brief The history of cleans: one JSON object per line (JSON Lines) in `history.jsonl`.
///
/// Each finished clean, dry runs included, adds a line. The file keeps the newest lines only. Readers skip lines they
/// cannot parse (a half-written line after a crash, an entry of a newer version) and say how many they skipped.

#ifndef HOUSE_CORE_STORE_HISTORY_HPP
#define HOUSE_CORE_STORE_HISTORY_HPP

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/result.hpp"
#include "platform/expected.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// What happened to one item in a clean.
struct HistoryItem final {
    std::string id;
    Outcome outcome{Outcome::kNothingToDo};
    std::uint64_t removed_bytes{0U};
    std::uint64_t files{0U};
    std::uint64_t errors{0U};
};

/// One clean.
struct HistoryEntry final {
    std::int64_t time{0};  ///< seconds since the epoch (core/clock)
    std::string plan_id;
    std::string user;
    bool dry_run{false};
    bool scheduled{false};
    std::uint64_t freed_bytes{0U};
    std::uint64_t removed_bytes{0U};
    std::vector<HistoryItem> items;
};

/// @return the entry for @p summary, made now (wall_now()). The messages of the items are not kept.
[[nodiscard]] HistoryEntry make_history_entry(const Summary& summary, std::string plan_id, std::string user,
                                              bool scheduled);

/// @return @p entry as one compact JSON object, without a newline; empty if it is too large to write.
[[nodiscard]] std::string serialize_history_entry(const HistoryEntry& entry);

/// Reads one line. Unknown keys are skipped.
/// @return kInvalidArgument for malformed JSON, a wrong type or an unknown outcome name.
[[nodiscard]] Expected<HistoryEntry> parse_history_entry(std::string_view line);

class History final {
public:
    static constexpr std::size_t kDefaultMaxEntries{1000U};
    /// Largest history file read: a bigger one is not trusted (see append() and read()).
    static constexpr std::size_t kMaxFileBytes{static_cast<std::size_t>(16U) << 20U};

    /// The history lives in @p file (absolute); its folder is made on the first append.
    explicit History(std::string file, std::size_t max_entries = kDefaultMaxEntries);
    ~History() = default;
    History(const History&) = delete;
    History& operator=(const History&) = delete;
    History(History&&) = delete;
    History& operator=(History&&) = delete;

    /// Adds @p entry as the last line (mode 0600). When the file then holds more than max_entries lines, it is
    /// rewritten atomically with the newest max_entries. A file above kMaxFileBytes is not read at all: it is
    /// replaced by a file with this entry alone.
    /// @return kOk; kResourceLimit when the entry is too large; the errors of the file operations.
    [[nodiscard]] takt::Status append(const HistoryEntry& entry);

    /// @return the entries, oldest first; none when the file is missing. Lines that do not parse are skipped, and
    ///         counted in @p skipped when it is given. kResourceLimit when the file is above kMaxFileBytes.
    [[nodiscard]] Expected<std::vector<HistoryEntry>> read(std::uint64_t* skipped = nullptr) const;

    [[nodiscard]] const std::string& file() const noexcept {
        return file_;
    }

private:
    std::string file_;
    std::size_t max_entries_;
    std::mutex mutex_;
};

}  // namespace house::core

#endif  // HOUSE_CORE_STORE_HISTORY_HPP
