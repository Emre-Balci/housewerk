/// @file list_all_format.hpp
/// @brief List-all as text and as JSON Lines: one line per entry as it is met, then the totals.

#ifndef HOUSE_FEATURES_LIST_ALL_LIST_ALL_FORMAT_HPP
#define HOUSE_FEATURES_LIST_ALL_LIST_ALL_FORMAT_HPP

#include <cstddef>
#include <string>
#include <string_view>

#include "features/list_all/list_all.hpp"

namespace house::list_all {

/// The most catalog items the text totals name; the JSON totals name all of them.
inline constexpr std::size_t kTextItems{30U};

/// @return one line, without a newline: category, kind, space on disk and path.
[[nodiscard]] std::string render_entry_text(const ListEntry& entry);

/// @return one compact JSON object, without a newline:
///         {"type":"entry","path","entry":"file|folder|link|other","kind","category","item"?,"size","bytes",
///         "counted","note"?}. "bytes" is the space on disk; "counted" is false for another hard link of a file
///         already listed, which the totals do not add again.
[[nodiscard]] std::string render_entry_json(const ListEntry& entry);

/// @return the totals as text: the sum, then the tables by category, by kind and by item.
[[nodiscard]] std::string render_totals_text(std::string_view path, const Totals& totals);

/// @return one compact JSON object, without a newline: {"type":"totals","schema":1,"path","files","folders","bytes",
///         "errors","cancelled","by_category":[...],"by_kind":[...],"by_item":[...]}.
[[nodiscard]] std::string render_totals_json(std::string_view path, const Totals& totals);

}  // namespace house::list_all

#endif  // HOUSE_FEATURES_LIST_ALL_LIST_ALL_FORMAT_HPP
