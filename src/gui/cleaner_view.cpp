#include "gui/cleaner_view.hpp"

#include <algorithm>
#include <set>

namespace house::gui {

namespace {

[[nodiscard]] char lower(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
}

[[nodiscard]] std::string lowered(const std::string& text) {
    std::string result{text};
    std::transform(result.begin(), result.end(), result.begin(), lower);
    return result;
}

[[nodiscard]] bool matches_search(const core::Item& item, const std::string& needle) {
    bool found{needle.empty()};
    if (!found) {
        found = (lowered(item.name).find(needle) != std::string::npos) ||
                (lowered(item.id).find(needle) != std::string::npos) ||
                (lowered(item.description).find(needle) != std::string::npos);
    }
    return found;
}

[[nodiscard]] bool is_empty(const core::Measurement& measurement) noexcept {
    const bool measured{(measurement.state == core::MeasureState::kMeasured) ||
                        (measurement.state == core::MeasureState::kPartial)};
    return (measurement.state == core::MeasureState::kAbsent) ||
           (measured && (measurement.bytes == 0U) && (measurement.files == 0U));
}

[[nodiscard]] bool shown(const Row& row, const ViewFilter& filter, const std::string& needle) {
    const bool in_group{filter.groups.empty() ||
                        (std::find(filter.groups.begin(), filter.groups.end(), row.item.group) != filter.groups.end())};
    const bool tagged{filter.tag.empty() || row.item.has_tag(filter.tag)};
    // An item not on this machine is never shown; an empty one only when asked.
    const bool present{(row.measurement.state != core::MeasureState::kAbsent) &&
                       (!filter.hide_empty || !is_empty(row.measurement))};
    return in_group && tagged && present && matches_search(row.item, needle);
}

/// The rows of @p group that @p filter shows, in the catalog's order, with the group's totals.
[[nodiscard]] ViewGroup collect_group(const std::vector<Row>& rows, const core::Group group, const ViewFilter& filter,
                                      const std::string& needle) {
    ViewGroup view{};
    view.group = group;
    for (std::size_t index{0U}; index < rows.size(); ++index) {
        const Row& row{rows[index]};
        if ((row.item.group != group) || !shown(row, filter, needle)) {
            continue;
        }
        view.rows.push_back(index);
        if (row.item.count_in_total && row.measurement.has_content()) {
            view.bytes += row.measurement.bytes;
        }
        if (row.ticked) {
            ++view.ticked;
        }
    }
    return view;
}

void sort_rows(const std::vector<Row>& rows, const ViewFilter& filter, std::vector<std::size_t>& indexes) {
    std::stable_sort(indexes.begin(), indexes.end(), [&rows, &filter](const std::size_t left, const std::size_t right) {
        const Row& a{rows[filter.descending ? right : left]};
        const Row& b{rows[filter.descending ? left : right]};
        return (filter.sort == SortBy::kName) ? (lowered(a.item.name) < lowered(b.item.name))
                                              : (a.measurement.bytes < b.measurement.bytes);
    });
}

}  // namespace

std::vector<ViewGroup> build_view(const std::vector<Row>& rows, const ViewFilter& filter) {
    const std::string needle{lowered(filter.search)};
    std::vector<ViewGroup> groups{};
    for (const core::Group group : core::kAllGroups) {
        ViewGroup view{collect_group(rows, group, filter, needle)};
        if (filter.sort != SortBy::kCatalog) {
            sort_rows(rows, filter, view.rows);
        }
        if (!view.rows.empty()) {
            groups.push_back(std::move(view));
        }
    }
    return groups;
}

std::vector<std::string> all_tags(const std::vector<Row>& rows) {
    std::set<std::string> tags{};
    for (const Row& row : rows) {
        tags.insert(row.item.tags.begin(), row.item.tags.end());
    }
    return std::vector<std::string>{tags.begin(), tags.end()};
}

void tick_group(std::vector<Row>& rows, const ViewGroup& view_group, const bool tick) {
    for (const std::size_t index : view_group.rows) {
        if ((index < rows.size()) && core::group_is_cleanable(rows[index].item.group)) {
            rows[index].ticked = tick;
        }
    }
}

}  // namespace house::gui
