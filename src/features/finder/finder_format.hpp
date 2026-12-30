/// @file finder_format.hpp
/// @brief `find-files`'s output: text for people and JSON (schema 1).

#ifndef HOUSE_FEATURES_FINDER_FINDER_FORMAT_HPP
#define HOUSE_FEATURES_FINDER_FINDER_FORMAT_HPP

#include <string>

#include "features/finder/finder.hpp"

namespace house::finder {

/// @return "2024-05-01": the day @p mtime falls on (UTC).
[[nodiscard]] std::string day_of(std::int64_t mtime);

[[nodiscard]] std::string render_text(const FindResult& result, const FindOptions& options);
[[nodiscard]] std::string render_json(const FindResult& result, const FindOptions& options);

}  // namespace house::finder

#endif  // HOUSE_FEATURES_FINDER_FINDER_FORMAT_HPP
