/// @file selection.hpp
/// @brief The options of `scan`, `plan` and `clean` and the rules that pick items from them: pure functions, so the
///        decisions (what is selected, whether a person is asked) can be tested without an engine.

#ifndef HOUSE_CLI_SELECTION_HPP
#define HOUSE_CLI_SELECTION_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/item.hpp"
#include "core/model/measurement.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

enum class CommandKind : std::uint8_t { kScan, kPlan, kClean };

/// How `plan` and `clean` choose their items: exactly one kind is required.
enum class SelectionKind : std::uint8_t {
    kNone,
    kGroups,  ///< --group=G,..: every item of those groups
    kItems,   ///< --item=ID ...: the items named one by one
    kTicked,  ///< --ticked: the items checked by default, adjusted by the settings file
};

/// What the command line of one command said, after it was checked.
struct CommandOptions final {
    CommandKind kind{CommandKind::kScan};
    bool json{false};
    bool dry_run{false};
    bool yes{false};
    bool trash{false};
    bool no_trash{false};  ///< delete for good what would go to the trash by default (the finder's items)
    bool snapshot{false};  ///< clean only: take a system snapshot first (snapper or Timeshift)
    /// clean only: a timer runs it. Needs --ticked (--group then narrows the ticked items), implies --yes, and the
    /// plan is never interactive: the policy's unattended rules apply even on a terminal. Recorded as scheduled.
    bool scheduled{false};
    bool ticked{false};
    bool all_users{false};
    std::vector<core::Group> groups;
    std::vector<std::string> tags;
    std::vector<std::string> items;
    std::vector<std::string> users;
    std::string mount;
    std::string custom_items;

    /// @return the kind of selection given (kNone when none; kGroups when several, which parsing refuses).
    [[nodiscard]] SelectionKind selection() const noexcept;
};

/// Splits "a,b,c" at commas.
/// @return false (and @p parts unspecified) for an empty text or an empty element ("a,,b", trailing comma).
[[nodiscard]] bool split_list(std::string_view text, std::vector<std::string>& parts);

/// Reads the arguments of a command. Options are `--flag` and `--name=value`; `--item=` may repeat. Refused: unknown
/// options, options of another command, positional arguments, a flag with a value, a value-less option, an option
/// given twice, unknown group names, invalid item ids, `--user` with `--all-users`, for `plan` and `clean` anything
/// but exactly one of `--group`, `--item` and `--ticked`, and `--json` on `clean` without `--yes` or `--dry-run`
/// (nobody could be asked on stdout).
/// @return kOk; kInvalidArgument with a sentence in @p error.
[[nodiscard]] takt::Status parse_command_options(CommandKind kind, takt::Span<const std::string_view> tokens,
                                                 CommandOptions& options, std::string& error);

/// Whether the plan is made for a person: false only for `--yes` without a terminal (a clean nobody watches: the
/// policy's unattended rules apply and packages need --item). `--yes` on a terminal skips the question but is still a
/// person's choice; without `--yes` the plan is for a person, who is asked or, with no terminal, refused later.
[[nodiscard]] constexpr bool plan_is_interactive(const bool yes, const bool terminal_input) noexcept {
    return terminal_input || !yes;
}

/// What `clean` does once the plan is printed.
enum class CleanDecision : std::uint8_t {
    kClean,  ///< go on: --yes, or a dry run (which changes nothing)
    kAsk,    ///< ask the person at the terminal
    kAbort,  ///< no terminal and no --yes: nothing is done
};

[[nodiscard]] constexpr CleanDecision decide_clean(const bool dry_run, const bool yes,
                                                   const bool terminal_input) noexcept {
    CleanDecision decision{CleanDecision::kAbort};
    if (dry_run || yes) {
        decision = CleanDecision::kClean;
    } else if (terminal_input) {
        decision = CleanDecision::kAsk;
    } else {
        // No one to ask and no --yes: abort.
    }
    return decision;
}

/// @return the indexes of the items in one of @p groups (all when empty) that have one of @p tags (any when empty),
///         in the order of @p items.
[[nodiscard]] std::vector<std::size_t> indexes_in(const std::vector<core::Item>& items,
                                                  const std::vector<core::Group>& groups,
                                                  const std::vector<std::string>& tags);

/// @return the first of @p tags that no item has; empty when all are known.
[[nodiscard]] std::string first_unknown_tag(const std::vector<core::Item>& items, const std::vector<std::string>& tags);

/// @return the indexes of the items named by @p ids, each once, in the order named. @p missing gets the first id no
///         item has (cleared when all exist).
[[nodiscard]] std::vector<std::size_t> indexes_of_ids(const std::vector<core::Item>& items,
                                                      const std::vector<std::string>& ids, std::string& missing);

/// @return the indexes of the items ticked: checked_by_default, plus the ids in @p checked, minus those in
///         @p unchecked (the user's settings).
[[nodiscard]] std::vector<std::size_t> indexes_ticked(const std::vector<core::Item>& items,
                                                      const std::vector<std::string>& checked,
                                                      const std::vector<std::string>& unchecked);

/// @return those of @p indexes whose measurement is on @p device, which must not be 0; measurements[k] is the
///         measurement of indexes[k].
[[nodiscard]] std::vector<std::size_t> keep_on_device(const std::vector<std::size_t>& indexes,
                                                      const std::vector<core::Measurement>& measurements,
                                                      std::uint64_t device);

}  // namespace house::cli

#endif  // HOUSE_CLI_SELECTION_HPP
