/// @file result.hpp
/// @brief ItemResult and Summary: what a clean did.

#ifndef HOUSE_CORE_MODEL_RESULT_HPP
#define HOUSE_CORE_MODEL_RESULT_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "takt/core/status.hpp"

namespace house::core {

enum class Outcome : std::uint8_t {
    kCleaned,      ///< everything planned was done
    kPartial,      ///< some of it was done; `errors` and `message` say what was not
    kNothingToDo,  ///< the plan had no work left (everything was skipped or already gone)
    kSkipped,      ///< not run: a guard refused it at clean time (a program started meanwhile)
    kFailed,       ///< nothing was done
    kCancelled,    ///< cancelled before or while it ran
    kDryRun,       ///< a dry run: nothing was changed
};

[[nodiscard]] std::string_view outcome_name(Outcome outcome) noexcept;
/// Reads a name written by outcome_name(). @return false (and leaves @p outcome) for any other text.
[[nodiscard]] bool parse_outcome(std::string_view name, Outcome& outcome) noexcept;
/// @return true for outcomes the user should look at: partial, skipped, failed.
[[nodiscard]] bool outcome_needs_attention(Outcome outcome) noexcept;

struct ItemResult final {
    std::string item_id;
    Outcome outcome{Outcome::kNothingToDo};
    /// What the walker removed (space on disk of the files whose last link went); an estimate for programs; in a
    /// dry run, the plan's estimate of what would be removed.
    std::uint64_t removed_bytes{0U};
    std::uint64_t files{0U};
    std::uint64_t errors{0U};
    /// Entries kept on purpose: too new, a folder that was not empty, a mount point.
    std::uint64_t kept{0U};
    /// A short, user-facing sentence: the first error, the skip reason, "restart Firefox to finish".
    std::string message;
    takt::Status status{takt::Status::kOk};
    bool needs_restart{false};
};

struct Summary final {
    std::vector<ItemResult> items;
    /// Free space gained, measured as the change of statvfs free blocks of each file system touched: honest when
    /// files were still open, unlike the sum of removed_bytes.
    std::uint64_t freed_bytes{0U};
    std::uint64_t removed_bytes{0U};
    bool dry_run{false};
    bool cancelled{false};
};

}  // namespace house::core

#endif  // HOUSE_CORE_MODEL_RESULT_HPP
