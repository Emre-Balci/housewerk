/// @file clean_view.hpp
/// @brief What the plan, progress and summary windows say: the words, the order and the numbers, as pure functions
///        of the window's state, without ImGui, so they are tested. They word things as the command line does
///        (src/cli/render.cpp): estimates are called estimates, a dry run says nothing was changed.

#ifndef HOUSE_GUI_CLEAN_VIEW_HPP
#define HOUSE_GUI_CLEAN_VIEW_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "gui/app_state.hpp"

namespace house::gui {

/// The name of the item @p id for the user: its name when the scan listed it, else the id.
[[nodiscard]] std::string item_title(const std::vector<Row>& rows, const std::string& id);

/// @return the command as a shell would take it: arguments with spaces or quotes are quoted.
[[nodiscard]] std::string command_text(const std::vector<std::string>& arguments);

/// @return "about 1.2 GiB" or "nothing to do" (an item whose plan has no work).
[[nodiscard]] std::string plan_item_estimate(const core::ItemPlan& item);
/// @return "delete /path  1.2 GiB, 3 files"
[[nodiscard]] std::string plan_root_line(const core::PlannedRoot& root);
/// @return "run /usr/bin/x a b  (what it does)"
[[nodiscard]] std::string plan_command_line(const core::PlannedCommand& command);
/// @return "set key = value in /path"
[[nodiscard]] std::string plan_edit_line(const core::PlannedEdit& edit);
/// @return "/path: reason (detail)"; the path is left out when the whole item was skipped.
[[nodiscard]] std::string plan_skipped_line(const core::Skipped& skipped);
/// @return how many items of @p plan have work.
[[nodiscard]] std::size_t plan_work_count(const core::Plan& plan) noexcept;
/// @return "Total: about X in N items (an estimate)", or with a dry run what that means.
[[nodiscard]] std::string plan_total_line(const core::Plan& plan);
/// @return true when some root of @p plan is moved to the trash.
[[nodiscard]] bool plan_uses_trash(const core::Plan& plan) noexcept;

/// What the progress window shows.
struct ProgressView final {
    std::string headline;     ///< "Cleaning: Firefox cache" or "Taking a snapshot first..."
    std::string where;        ///< the path or command the item works on (first of them), may be empty
    std::string counts;       ///< "2 of 5 items done"
    std::string removed;      ///< "Removed so far: 1.2 GiB"
    float fraction{0.0F};     ///< 0..1 of items done
    bool can_cancel{true};    ///< false while the snapshot is taken: it finishes first
    std::string cancel_note;  ///< what cancelling does
};

[[nodiscard]] ProgressView progress_of(const AppState& state);

enum class Tone : std::uint8_t {
    kBad,      ///< failed
    kWarn,     ///< partial, skipped, cancelled
    kGood,     ///< cleaned
    kNeutral,  ///< nothing to do, dry run
};

[[nodiscard]] Tone outcome_tone(core::Outcome outcome) noexcept;
/// @return the outcome in words for a person ("failed", "partly cleaned", "would be removed (dry run)").
[[nodiscard]] std::string outcome_words(core::Outcome outcome);

/// One line of the summary.
struct SummaryRow final {
    std::string title;
    std::string outcome;  ///< outcome_words()
    Tone tone{Tone::kNeutral};
    std::string removed;  ///< "1.2 GiB"
    std::string message;
};

/// @return the results ordered as core::order_summary() orders them (failed, partial, skipped, cancelled, cleaned by
///         size, dry runs, nothing to do), named by @p rows.
[[nodiscard]] std::vector<SummaryRow> summary_rows(const core::Summary& summary, const std::vector<Row>& rows);

/// "Freed: X (free space gained on disk)", or for a dry run what would be removed.
[[nodiscard]] std::string summary_freed_line(const core::Summary& summary);
/// The honest notes under the summary: caches refill, programs to restart, the trash, a dry run, a snapshot, a
/// cancelled clean. @p used_trash: the plan moved things to the trash; @p snapshot_taken: a snapshot came first.
[[nodiscard]] std::vector<std::string> summary_notes(const core::Summary& summary, const std::vector<Row>& rows,
                                                     bool used_trash, bool snapshot_taken);

}  // namespace house::gui

#endif  // HOUSE_GUI_CLEAN_VIEW_HPP
