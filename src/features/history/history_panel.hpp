/// @file history_panel.hpp
/// @brief The History panel, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_HISTORY_HISTORY_PANEL_HPP
#define HOUSE_FEATURES_HISTORY_HISTORY_PANEL_HPP

#include "gui/gui_context.hpp"
#include "takt/core/status.hpp"

namespace house::gui {

/// Registers the History panel.
[[nodiscard]] takt::Status register_history_panels(GuiContext& context) noexcept;

}  // namespace house::gui

#endif  // HOUSE_FEATURES_HISTORY_HISTORY_PANEL_HPP
