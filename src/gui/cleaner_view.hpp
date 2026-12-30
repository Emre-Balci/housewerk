/// @file cleaner_view.hpp
/// @brief What the cleaner list shows of the rows: filtered, grouped by safety tier, sorted, with totals. Pure
///        functions of the window's state, without ImGui, so they are tested.

#ifndef HOUSE_GUI_CLEANER_VIEW_HPP
#define HOUSE_GUI_CLEANER_VIEW_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/model/item.hpp"
#include "gui/app_state.hpp"

namespace house::gui {

enum class SortBy : std::uint8_t {
    kCatalog,  ///< the catalog's own order (providers, then their items)
    kName,
    kSize,
};

struct ViewFilter final {
    /// Groups shown; all when empty.
    std::vector<core::Group> groups;
    /// Only rows with this tag; any when empty.
    std::string tag;
    /// Only rows whose name, id or description contains this text (case ignored); any when empty.
    std::string search;
    /// Leave out rows measured as empty (0 bytes and no files) and rows not on this machine.
    bool hide_empty{true};
    SortBy sort{SortBy::kCatalog};
    bool descending{false};
};

/// One group of the list and the rows shown in it.
struct ViewGroup final {
    core::Group group{core::Group::kSafe};
    std::vector<std::size_t> rows;  ///< indexes into AppState::rows, in display order
    std::uint64_t bytes{0U};        ///< the counted size of the rows shown
    std::size_t ticked{0U};         ///< how many of them are ticked
};

/// @return the groups to show, in the order of the safety tiers, each with its rows filtered and sorted. Groups with
///         no row shown are left out.
[[nodiscard]] std::vector<ViewGroup> build_view(const std::vector<Row>& rows, const ViewFilter& filter);

/// @return every tag of @p rows, sorted, each once (for the tag filter).
[[nodiscard]] std::vector<std::string> all_tags(const std::vector<Row>& rows);

/// Ticks (@p tick) or unticks every cleanable row of @p view_group.
void tick_group(std::vector<Row>& rows, const ViewGroup& view_group, bool tick);

}  // namespace house::gui

#endif  // HOUSE_GUI_CLEANER_VIEW_HPP
