/// @file network_panel.hpp
/// @brief The Network panel, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_NETWORK_NETWORK_PANEL_HPP
#define HOUSE_FEATURES_NETWORK_NETWORK_PANEL_HPP

#include "gui/gui_context.hpp"
#include "takt/core/status.hpp"

namespace house::gui {

/// Registers the Network panel.
[[nodiscard]] takt::Status register_network_panels(GuiContext& context) noexcept;

}  // namespace house::gui

#endif  // HOUSE_FEATURES_NETWORK_NETWORK_PANEL_HPP
