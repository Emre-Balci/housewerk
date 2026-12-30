/// @file settings_panel.hpp
/// @brief The settings window: exclusions, custom items and settings edited in place, checked as the engine will read
///        them (docs/ARCHITECTURE.md, 9). Files are read and written on a worker (settings_store.hpp); the panel never
///        touches one.

#ifndef HOUSE_GUI_SETTINGS_PANEL_HPP
#define HOUSE_GUI_SETTINGS_PANEL_HPP

#include <functional>
#include <memory>

#include "gui/app_state.hpp"
#include "gui/gui_context.hpp"

namespace house::gui {

/// @param state the window's state (the panel reads whether a clean runs).
/// @param restart_engine called when the user asks to apply the saved files now: it replaces the open engine by a
///        new one of the same kind, which reads them.
[[nodiscard]] std::unique_ptr<Panel> make_settings_panel(const AppState& state, std::function<void()> restart_engine);

}  // namespace house::gui

#endif  // HOUSE_GUI_SETTINGS_PANEL_HPP
