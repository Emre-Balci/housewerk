#include "core/clock.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <ctime>

static_assert(std::atomic<bool>::is_always_lock_free);
static_assert(std::atomic<std::int64_t>::is_always_lock_free);

namespace house::core {

namespace {

std::atomic<bool> g_fixed_active{false};
std::atomic<std::int64_t> g_fixed_value{0};

}  // namespace

std::int64_t wall_now() noexcept {
    std::int64_t now{0};
    if (g_fixed_active.load()) {
        now = g_fixed_value.load();
    } else {
        struct timespec spec{};
        if (::clock_gettime(CLOCK_REALTIME, &spec) == 0) {
            now = std::int64_t{spec.tv_sec};
        }
    }
    return now;
}

std::int64_t wall_now_ms() noexcept {
    constexpr std::int64_t kMsPerSecond{1000};
    constexpr std::int64_t kNsPerMs{1000000};
    std::int64_t now{0};
    if (g_fixed_active.load()) {
        now = g_fixed_value.load() * kMsPerSecond;
    } else {
        struct timespec spec{};
        if (::clock_gettime(CLOCK_REALTIME, &spec) == 0) {
            now = (std::int64_t{spec.tv_sec} * kMsPerSecond) + (std::int64_t{spec.tv_nsec} / kNsPerMs);
        }
    }
    return now;
}

ScopedFixedWallClock::ScopedFixedWallClock(const std::int64_t unix_seconds) noexcept
    : previous_active_{g_fixed_active.load()}, previous_value_{g_fixed_value.load()} {
    g_fixed_value.store(unix_seconds);
    g_fixed_active.store(true);
}

ScopedFixedWallClock::~ScopedFixedWallClock() {
    g_fixed_value.store(previous_value_);
    g_fixed_active.store(previous_active_);
}

std::string format_utc(const std::int64_t unix_seconds) {
    std::string text{};
    const time_t seconds{static_cast<time_t>(unix_seconds)};
    struct tm parts{};
    if ((static_cast<std::int64_t>(seconds) == unix_seconds) && (::gmtime_r(&seconds, &parts) != nullptr)) {
        std::array<char, 64U> buffer{};
        const int year{parts.tm_year + 1900};
        // The year is limited so that the text always has four digits and fits the buffer.
        if ((year >= 0) && (year <= 9999)) {
            const int size{std::snprintf(buffer.data(), buffer.size(), "%04d-%02d-%02dT%02d:%02d:%02dZ", year,
                                         parts.tm_mon + 1, parts.tm_mday, parts.tm_hour, parts.tm_min, parts.tm_sec)};
            if ((size > 0) && (static_cast<std::size_t>(size) < buffer.size())) {
                text.assign(buffer.data(), static_cast<std::size_t>(size));
            }
        }
    }
    return text;
}

}  // namespace house::core
