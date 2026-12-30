/// @file cleaner_panel.hpp
/// @brief The cleaner list: scan, tick, plan, confirm, clean, and the summary (docs/ARCHITECTURE.md, 9). It reads the
///        window's state and sends requests; it never blocks.

#ifndef HOUSE_GUI_CLEANER_PANEL_HPP
#define HOUSE_GUI_CLEANER_PANEL_HPP

#include <memory>
#include <string_view>

#include "gui/app_state.hpp"
#include "gui/backend.hpp"
#include "gui/gui_context.hpp"

namespace house::gui {

/// The cleaner panel's title(): the one panel that works through the engine, wherever it runs.
inline constexpr std::string_view kCleanerTitle{"Cleaner"};

[[nodiscard]] std::unique_ptr<Panel> make_cleaner_panel(AppState& state, Backend& backend);

}  // namespace house::gui

#endif  // HOUSE_GUI_CLEANER_PANEL_HPP
