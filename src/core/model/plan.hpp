/// @file plan.hpp
/// @brief Plan: exactly what a clean will do, which the user confirms (docs/ARCHITECTURE.md, 5.2).
///
/// A plan names every root it will delete with the identity it had when planning (so a root replaced since is
/// skipped), every program it will run with its full command line, and what it refused and why. Only the engine
/// makes plans, after its guards; a plan from elsewhere (a client of the server) is never trusted.

#ifndef HOUSE_CORE_MODEL_PLAN_HPP
#define HOUSE_CORE_MODEL_PLAN_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/fs_delete.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// What to do with one planned root.
enum class RootAction : std::uint8_t {
    kDelete,          ///< remove it and everything inside
    kDeleteContents,  ///< remove what is inside the folder, keep the folder
    kTruncate,        ///< empty the regular file, keep it (a log a service keeps open)
    kTrash,           ///< move it to the freedesktop.org trash of its file system
};

[[nodiscard]] std::string_view root_action_name(RootAction action) noexcept;
/// @return kOk and @p action for a name of root_action_name(); kInvalidArgument otherwise.
[[nodiscard]] takt::Status parse_root_action(std::string_view name, RootAction& action) noexcept;

struct PlannedRoot final {
    std::string path;  ///< absolute, normalized
    platform::PathIdentity identity;
    RootAction action{RootAction::kDelete};
    std::uint64_t bytes{0U};  ///< space on disk when planned (an estimate of what is freed)
    std::uint64_t files{0U};
};

/// A program the clean runs, written out in full for the user to read.
struct PlannedCommand final {
    std::vector<std::string> arguments;  ///< arguments[0] is an absolute path
    /// A short sentence for the user: what the program does.
    std::string description;
    /// false for steps that must not be cut short (removing packages): cancel waits for them.
    bool interruptible{true};
    std::uint32_t timeout_seconds{600U};
};

/// A setting the clean writes into a settings file (JSON with comments): only that value changes, every other byte
/// of the file stays.
struct PlannedEdit final {
    std::string path;   ///< absolute, normalized: a regular file, never a link
    std::string key;    ///< the top-level member
    std::string value;  ///< JSON text written as its value
    std::string description;
};

/// Why the planner left something out.
enum class SkipReason : std::uint8_t {
    kProtected,     ///< a protected path or a path above one
    kTooBroad,      ///< a folder that may not be emptied as a whole (~/.cache)
    kForeignFs,     ///< on a pseudo, network or foreign file system
    kExcluded,      ///< the user's exclusions
    kPolicy,        ///< the system policy
    kGone,          ///< it no longer exists
    kTooNew,        ///< younger than the item's age limit
    kKeptNewest,    ///< one of the newest entries the item keeps
    kInUse,         ///< a program that must not run while it is cleaned is running
    kNeedsRoot,     ///< needs root, which this run does not have
    kNotPermitted,  ///< not allowed in this mode (a non-interactive clean of a group the policy does not allow)
    kUnsafePath,    ///< not a usable path (relative, "..", a wildcard that reached a link)
    kError,         ///< the handler could not make a plan (an unreadable folder, a program that failed)
};

[[nodiscard]] std::string_view skip_reason_name(SkipReason reason) noexcept;
/// Reads a name written by skip_reason_name(). @return false (and leaves @p reason) for any other text.
[[nodiscard]] bool parse_skip_reason(std::string_view name, SkipReason& reason) noexcept;

struct Skipped final {
    std::string path;  ///< what was left out; empty when the whole item was
    SkipReason reason{SkipReason::kProtected};
    std::string detail;
};

/// The plan of one item.
struct ItemPlan final {
    std::string item_id;
    std::vector<PlannedRoot> roots;
    std::vector<PlannedCommand> commands;
    std::vector<PlannedEdit> edits;
    std::vector<Skipped> skipped;
    /// The age limit the walker applies inside the roots (from the item), in seconds; 0 for none.
    std::uint64_t min_age_seconds{0U};
    /// The handler's own estimate when roots alone do not tell (packages, images); otherwise the roots' sum.
    std::uint64_t estimated_bytes{0U};
    /// Sockets, FIFOs and devices inside the roots are left alone (old files in /tmp).
    bool keep_special{false};

    [[nodiscard]] bool has_work() const noexcept {
        return !roots.empty() || !commands.empty() || !edits.empty();
    }
};

struct Plan final {
    /// Made by the engine; a clean request names it, and a stale or unknown id is refused.
    std::string id;
    std::int64_t created_unix{0};
    std::int64_t expires_unix{0};
    bool dry_run{false};
    std::vector<ItemPlan> items;

    [[nodiscard]] std::uint64_t estimated_bytes() const noexcept {
        std::uint64_t total{0U};
        for (const ItemPlan& item : items) {
            total += item.estimated_bytes;
        }
        return total;
    }
};

}  // namespace house::core

#endif  // HOUSE_CORE_MODEL_PLAN_HPP
