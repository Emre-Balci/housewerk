/// @file plan_panel.hpp
/// @brief The three modal windows of a clean (docs/ARCHITECTURE.md, 9): the plan (what exactly will happen, with the
///        options), the progress (the item running, how far, cancel) and the summary (what happened, in
///        DiskCleaner's order). The words come from clean_view; this file only draws them and sends requests.
///        Nothing here blocks.

#ifndef HOUSE_GUI_PLAN_PANEL_HPP
#define HOUSE_GUI_PLAN_PANEL_HPP

#include <string>
#include <vector>

#include "gui/app_state.hpp"
#include "gui/backend.hpp"

namespace house::gui {

class CleanFlow final {
public:
    CleanFlow(AppState& state, Backend& backend) noexcept : state_{&state}, backend_{&backend} {}

    /// Asks the engine for a plan of @p ids with the options as they are now; the plan window opens when it arrives.
    void request_plan(std::vector<std::string> ids);

    /// Draws whichever of the windows is due, inside the window of the panel that owns this flow.
    /// @return true in the frame when the summary was closed: the caller rescans.
    [[nodiscard]] bool draw();

private:
    void replan();
    void draw_plan();
    /// The trash, dry-run and snapshot options; changing one of the first two plans again.
    void draw_plan_options(bool planning);
    /// Each item of the plan: its roots, commands, edits and what was skipped.
    void draw_plan_items(const core::Plan& plan, bool planning);
    /// The total, Clean and Cancel.
    void draw_plan_buttons(const core::Plan& plan, bool planning);
    void draw_progress();
    [[nodiscard]] bool draw_summary();

    AppState* state_;
    Backend* backend_;
    std::vector<std::string> ids_;  ///< what the shown plan was made for
    bool trash_{false};
    bool dry_run_{false};
    bool snapshot_{false};
    bool cancel_requested_{false};
};

}  // namespace house::gui

#endif  // HOUSE_GUI_PLAN_PANEL_HPP
