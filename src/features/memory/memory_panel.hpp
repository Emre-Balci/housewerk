/// @file memory_panel.hpp
/// @brief The Memory panel, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_MEMORY_MEMORY_PANEL_HPP
#define HOUSE_FEATURES_MEMORY_MEMORY_PANEL_HPP

#include "gui/gui_context.hpp"
#include "takt/core/status.hpp"

namespace house::gui {

/// Registers the Memory panel.
[[nodiscard]] takt::Status register_memory_panels(GuiContext& context) noexcept;

}  // namespace house::gui

#endif  // HOUSE_FEATURES_MEMORY_MEMORY_PANEL_HPP
