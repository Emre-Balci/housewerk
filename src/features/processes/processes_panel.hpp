/// @file processes_panel.hpp
/// @brief The Processes panel, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_PROCESSES_PROCESSES_PANEL_HPP
#define HOUSE_FEATURES_PROCESSES_PROCESSES_PANEL_HPP

#include "gui/gui_context.hpp"
#include "takt/core/status.hpp"

namespace house::gui {

/// Registers the Processes panel.
[[nodiscard]] takt::Status register_processes_panels(GuiContext& context) noexcept;

}  // namespace house::gui

#endif  // HOUSE_FEATURES_PROCESSES_PROCESSES_PANEL_HPP
