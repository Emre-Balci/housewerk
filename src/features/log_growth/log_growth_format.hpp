/// @file log_growth_format.hpp
/// @brief The text of `housewerk log-growth`: the fastest growing logs, the limits in force, and the advice.

#ifndef HOUSE_FEATURES_LOG_GROWTH_LOG_GROWTH_FORMAT_HPP
#define HOUSE_FEATURES_LOG_GROWTH_LOG_GROWTH_FORMAT_HPP

#include <cstddef>
#include <cstdint>
#include <string>

#include "features/log_growth/log_limits.hpp"

namespace house::loggrowth {

/// @return @p seconds as "5 hours" (under two days) or "12 days".
[[nodiscard]] std::string span_text(std::int64_t seconds);

/// @return how @p log's rate was found, for the person: "since its last rotation, 20 hours ago".
[[nodiscard]] std::string how_measured(const Log& log);

/// @return the report as text, listing the @p top fastest logs.
[[nodiscard]] std::string render_text(const Report& report, std::size_t top);

}  // namespace house::loggrowth

#endif  // HOUSE_FEATURES_LOG_GROWTH_LOG_GROWTH_FORMAT_HPP
