/// @file fleet_panel.hpp
/// @brief The Fleet panel, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_FLEET_FLEET_PANEL_HPP
#define HOUSE_FEATURES_FLEET_FLEET_PANEL_HPP

#include "gui/gui_context.hpp"
#include "takt/core/status.hpp"

namespace house::gui {

/// Registers the Fleet panel.
[[nodiscard]] takt::Status register_fleet_panels(GuiContext& context) noexcept;

}  // namespace house::gui

#endif  // HOUSE_FEATURES_FLEET_FLEET_PANEL_HPP
