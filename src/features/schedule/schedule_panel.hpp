/// @file schedule_panel.hpp
/// @brief The Schedule panel, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_SCHEDULE_SCHEDULE_PANEL_HPP
#define HOUSE_FEATURES_SCHEDULE_SCHEDULE_PANEL_HPP

#include "gui/gui_context.hpp"
#include "takt/core/status.hpp"

namespace house::gui {

/// Registers the Schedule panel.
[[nodiscard]] takt::Status register_schedule_panels(GuiContext& context) noexcept;

}  // namespace house::gui

#endif  // HOUSE_FEATURES_SCHEDULE_SCHEDULE_PANEL_HPP
