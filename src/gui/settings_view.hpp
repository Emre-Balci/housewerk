/// @file settings_view.hpp
/// @brief What the settings panel checks while the user types: the exclusions text, the custom items text and one
///        project folder. Pure functions of text (no ImGui, no files), so tests call them directly and the window's
///        thread may call them every frame.

#ifndef HOUSE_GUI_SETTINGS_VIEW_HPP
#define HOUSE_GUI_SETTINGS_VIEW_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/registry/registry.hpp"
#include "platform/environment.hpp"

namespace house::gui {

/// The largest exclusions text and custom items text the engine reads; a longer text is ignored by it, so it is
/// refused here.
constexpr std::size_t kMaxExclusionsText{static_cast<std::size_t>(1U) << 20U};
constexpr std::size_t kMaxCustomItemsText{static_cast<std::size_t>(4U) << 20U};
/// The largest default minimum age the panel accepts (100 years).
constexpr std::uint32_t kMaxAgeDays{36500U};

/// One thing wrong in a text.
struct Problem final {
    std::uint32_t line{0U};  ///< the line, counted from 1; 0 when it is not about one line
    std::string where;       ///< the text of the line, or the id of the item; may be empty
    std::string message;
};

/// The verdict on one text.
struct TextCheck final {
    bool valid{true};
    std::size_t entries{0U};  ///< exclusions (paths and items) or custom items that are understood
    std::vector<Problem> problems;
};

/// Checks @p text as the engine reads exclusions.txt for @p environment: every line it would ignore is a problem.
[[nodiscard]] TextCheck check_exclusions(std::string_view text, const platform::UserEnvironment& environment);

/// Checks @p text as the engine reads custom-items.json: the same loader (JSON, item shape, handlers of
/// @p registries, the custom item rules), then each item's paths for @p environment. The guards' list of protected
/// paths is not consulted here: the engine refuses those when it plans.
[[nodiscard]] TextCheck check_custom_items(std::string_view text, const core::Registries& registries,
                                           const platform::UserEnvironment& environment);

/// The verdict on a project folder the user typed.
struct FolderCheck final {
    std::string path;     ///< the folder as it would be stored (`~` and variables expanded, normalized)
    std::string problem;  ///< empty when the folder is acceptable
};

/// Checks @p typed against the folders already in the list @p existing.
[[nodiscard]] FolderCheck check_project_folder(std::string_view typed, const platform::UserEnvironment& environment,
                                               const std::vector<std::string>& existing);

/// @return one line for a problem: "line 3 (text): reason", or "item: reason".
[[nodiscard]] std::string problem_text(const Problem& problem);

}  // namespace house::gui

#endif  // HOUSE_GUI_SETTINGS_VIEW_HPP
