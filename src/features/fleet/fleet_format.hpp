/// @file fleet_format.hpp
/// @brief What `housewerk fleet` shows: the cells of each server's row, the totals' sentence, and the JSON.

#ifndef HOUSE_FEATURES_FLEET_FLEET_FORMAT_HPP
#define HOUSE_FEATURES_FLEET_FLEET_FORMAT_HPP

#include <string>
#include <vector>

#include "features/fleet/fleet.hpp"

namespace house::fleet {

/// One server's row: what it is, what it could free, its fullest file system, its restarts and reboot; for a server
/// that did not answer, why (in `problem`, the other cells empty).
struct Row final {
    std::string server;
    std::string could_free;
    std::string lowest_space;
    std::string restarts;
    std::string reboot;
    std::string problem;
};

/// @return the row of @p result.
[[nodiscard]] Row row_of(const HostResult& result);

/// @return the headings of the columns, in the order of Row.
[[nodiscard]] std::vector<std::string> headings();

/// @return the sentences under the table: how many servers answered, what all could free (by group), and how many
///         need a restart or a reboot.
[[nodiscard]] std::string totals_text(const Totals& totals);

/// @return {"fleet": 1, "servers": [...], "total": {...}}: each server's destination, whether it answered, its
///         problem or its whole summary (core::write_summary), and the totals.
[[nodiscard]] std::string render_json(const std::vector<HostResult>& results);

}  // namespace house::fleet

#endif  // HOUSE_FEATURES_FLEET_FLEET_FORMAT_HPP
