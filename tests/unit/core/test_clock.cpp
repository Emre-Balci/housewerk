#include <cstdint>
#include <string>

#include "core/clock.hpp"
#include "test_framework.hpp"

using house::core::format_utc;
using house::core::ScopedFixedWallClock;
using house::core::wall_now;
using house::core::wall_now_ms;

TEST_CASE(wall_now_is_after_2024_by_default) {
    CHECK(wall_now() > 1700000000);
}

TEST_CASE(fixed_clock_overrides_and_restores) {
    const std::int64_t before{wall_now()};
    {
        const ScopedFixedWallClock fixed{1796695316};
        CHECK(wall_now() == 1796695316);
        {
            const ScopedFixedWallClock inner{42};
            CHECK(wall_now() == 42);
        }
        CHECK(wall_now() == 1796695316);
    }
    CHECK(wall_now() >= before);
    CHECK(wall_now() != 1796695316);
}

TEST_CASE(wall_now_ms_follows_the_same_clock) {
    const std::int64_t seconds{wall_now()};
    const std::int64_t ms{wall_now_ms()};
    CHECK(ms >= seconds * 1000);
    CHECK(ms < (wall_now() + 1) * 1000);
    {
        const ScopedFixedWallClock fixed{1796695316};
        CHECK(wall_now_ms() == 1796695316000);
    }
    CHECK(wall_now_ms() != 1796695316000);
}

TEST_CASE(format_utc_is_iso_8601) {
    CHECK(format_utc(0) == "1970-01-01T00:00:00Z");
    CHECK(format_utc(1796695316) == "2026-12-08T02:01:56Z");
    CHECK(format_utc(951782400) == "2000-02-29T00:00:00Z");
}

TEST_CASE(format_utc_refuses_what_it_cannot_show) {
    CHECK(format_utc(-100000000000000).empty());
    CHECK(format_utc(900000000000000).empty());
}
