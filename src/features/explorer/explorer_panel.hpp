/// @file explorer_panel.hpp
/// @brief The Explorer panel, registered by the generated feature registration (cmake/Features.cmake).

#ifndef HOUSE_FEATURES_EXPLORER_EXPLORER_PANEL_HPP
#define HOUSE_FEATURES_EXPLORER_EXPLORER_PANEL_HPP

#include "gui/gui_context.hpp"
#include "takt/core/status.hpp"

namespace house::gui {

/// Registers the Explorer panel, which opens its own session on a worker thread (context.open_session) when it needs
/// the catalog or the exclusions file.
[[nodiscard]] takt::Status register_explorer_panels(GuiContext& context) noexcept;

}  // namespace house::gui

#endif  // HOUSE_FEATURES_EXPLORER_EXPLORER_PANEL_HPP
