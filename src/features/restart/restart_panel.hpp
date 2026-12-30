/// @file restart_panel.hpp
/// @brief The Restarts panel, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_RESTART_RESTART_PANEL_HPP
#define HOUSE_FEATURES_RESTART_RESTART_PANEL_HPP

#include "gui/gui_context.hpp"
#include "takt/core/status.hpp"

namespace house::gui {

/// Registers the Restarts panel.
[[nodiscard]] takt::Status register_restart_panels(GuiContext& context) noexcept;

}  // namespace house::gui

#endif  // HOUSE_FEATURES_RESTART_RESTART_PANEL_HPP
