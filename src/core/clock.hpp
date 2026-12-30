/// @file clock.hpp
/// @brief The only reader of the wall clock (AGENTS.md, "Deviations from taktwerk").
///
/// File ages and history timestamps need the calendar time. Everything reads it through wall_now(), so a test can
/// fix it with ScopedFixedWallClock. Durations and timeouts never use it: they come from takt::MonotonicClock.

#ifndef HOUSE_CORE_CLOCK_HPP
#define HOUSE_CORE_CLOCK_HPP

#include <cstdint>
#include <string>

namespace house::core {

/// @return seconds since the epoch (UTC), or the fixed value while a ScopedFixedWallClock lives.
[[nodiscard]] std::int64_t wall_now() noexcept;

/// @return milliseconds since the epoch (UTC), for log lines; while a ScopedFixedWallClock lives, its seconds × 1000.
[[nodiscard]] std::int64_t wall_now_ms() noexcept;

/// Makes wall_now() return a fixed value while it lives, for tests. Restores the previous state when destroyed.
/// The value is process-wide, so only one is meaningful at a time.
class ScopedFixedWallClock final {
public:
    explicit ScopedFixedWallClock(std::int64_t unix_seconds) noexcept;
    ~ScopedFixedWallClock();
    ScopedFixedWallClock(const ScopedFixedWallClock&) = delete;
    ScopedFixedWallClock& operator=(const ScopedFixedWallClock&) = delete;
    ScopedFixedWallClock(ScopedFixedWallClock&&) = delete;
    ScopedFixedWallClock& operator=(ScopedFixedWallClock&&) = delete;

private:
    bool previous_active_;
    std::int64_t previous_value_;
};

/// @return @p unix_seconds as "2026-12-08T02:01:56Z" (UTC, no locale); an empty string if it cannot be represented.
[[nodiscard]] std::string format_utc(std::int64_t unix_seconds);

}  // namespace house::core

#endif  // HOUSE_CORE_CLOCK_HPP
