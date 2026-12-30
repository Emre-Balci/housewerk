#include "core/format.hpp"

#include <array>
#include <string_view>

namespace house::core {

namespace {

constexpr std::uint64_t kUnit{1024U};

}  // namespace

std::string format_bytes(const std::uint64_t bytes) {
    constexpr std::array<std::string_view, 6U> kNames{"KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    if (bytes < kUnit) {
        return std::to_string(bytes) + " B";
    }
    // Tenths of the unit, computed in integers: exact, and no floating point.
    std::uint64_t whole{bytes / kUnit};
    std::uint64_t rest{bytes % kUnit};
    std::size_t unit{0U};
    while ((whole >= kUnit) && ((unit + 1U) < kNames.size())) {
        rest = whole % kUnit;
        whole /= kUnit;
        ++unit;
    }
    std::uint64_t tenths{((rest * 10U) + (kUnit / 2U)) / kUnit};
    if (tenths == 10U) {
        ++whole;
        tenths = 0U;
    }
    if ((whole == kUnit) && ((unit + 1U) < kNames.size())) {
        // Rounded up to the next unit: 1023.95 KiB is 1.0 MiB.
        whole = 1U;
        ++unit;
    }
    return std::to_string(whole) + "." + std::to_string(tenths) + " " + std::string{kNames[unit]};
}

}  // namespace house::core
