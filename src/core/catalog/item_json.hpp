/// @file item_json.hpp
/// @brief Items as JSON: the schema of data/catalog/*.json and of custom-items.json (docs/ARCHITECTURE.md, 4.4).
///
/// ```json
/// {
///   "schema": 1,
///   "items": [
///     {
///       "id": "user.cache.thumbnails",
///       "name": "Thumbnails",
///       "description": "Small pictures of files and folders. Made again when needed.",
///       "group": "safe",
///       "scope": "user",
///       "tags": ["desktop"],
///       "action": "delete-contents",
///       "probe": {"id": "size"},
///       "paths": ["${XDG_CACHE_HOME}/thumbnails"],
///       "min_age_days": 0,
///       "keep_newest": 0,
///       "guard_process": [],
///       "checked_by_default": true,
///       "recyclable": false,
///       "count_in_total": true,
///       "needs_restart_check": false
///     }
///   ]
/// }
/// ```
/// `id`, `name` and `group` are required. `action` and `probe` are a handler id, or an object with `id` and
/// parameters, each a string or an array of strings. `probe` defaults to "size"; `scope` to default_scope() of the
/// group (system for system, hidden and reference items, user otherwise); reference items have no action. Unknown
/// members are ignored, so newer files still load. Items are templates: user-scoped ones are made once per target user
/// (instantiate_items()).

#ifndef HOUSE_CORE_CATALOG_ITEM_JSON_HPP
#define HOUSE_CORE_CATALOG_ITEM_JSON_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/item.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// A problem found while loading items: shown to the user for custom items, a test failure for built-in ones.
struct LoadIssue final {
    std::string source;   ///< "data/catalog/browsers.json", "~/.config/housewerk/custom-items.json"
    std::string item_id;  ///< empty when the problem is the file's
    std::string message;
};

inline constexpr std::uint32_t kItemSchema{1U};
/// The most items one file may hold.
inline constexpr std::size_t kMaxItemsPerFile{5000U};

/// Parses @p json (from @p source) and appends its items to @p items. An item with an unknown group or scope, or
/// without id, name or group, is skipped and reported in @p issues; the shape of an item that parses is not checked
/// here (check_item_shape and the handlers do that).
/// @return kOk; kInvalidArgument when the file is not a catalog (no "items" array, broken JSON, a member with a
///         value of the wrong type: nothing is appended, one issue says so); kNotSupported for a newer schema;
///         kResourceLimit above kMaxItemsPerFile.
[[nodiscard]] takt::Status parse_items(std::string_view json, std::string_view source, std::vector<Item>& items,
                                       std::vector<LoadIssue>& issues);

}  // namespace house::core

#endif  // HOUSE_CORE_CATALOG_ITEM_JSON_HPP
