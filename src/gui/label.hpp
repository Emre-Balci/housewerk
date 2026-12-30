/// @file label.hpp
/// @brief Labels that can be translated without changing which widget they are.

#ifndef HOUSE_GUI_LABEL_HPP
#define HOUSE_GUI_LABEL_HPP

#include <string>
#include <string_view>

namespace house::gui {

/// @return @p label for the person to read, with @p id as the ImGui identity (`label###id`): translating the label
/// never changes which widget, window or saved layout it is. Use it for windows, popups, tree nodes and headers.
[[nodiscard]] inline std::string with_id(const std::string_view label, const std::string_view id) {
    std::string result{label};
    result += "###";
    result += id;
    return result;
}

}  // namespace house::gui

#endif  // HOUSE_GUI_LABEL_HPP
