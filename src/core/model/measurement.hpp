/// @file measurement.hpp
/// @brief Measurement: what a probe found for one item during a scan.

#ifndef HOUSE_CORE_MODEL_MEASUREMENT_HPP
#define HOUSE_CORE_MODEL_MEASUREMENT_HPP

#include <cstdint>
#include <string>
#include <string_view>

#include "takt/core/status.hpp"

namespace house::core {

enum class MeasureState : std::uint8_t {
    kPending,      ///< not measured yet
    kMeasured,     ///< measured completely
    kPartial,      ///< measured, but some of it could not be read: the size is at least this
    kAbsent,       ///< nothing there (the program is not installed, the folder does not exist): hidden by default
    kUnavailable,  ///< cannot be measured in this run (needs root, a tool is missing): `note` says why
    kFailed,       ///< the probe failed: `status` and `note` say how
    kCancelled,    ///< the scan was cancelled before the item was done
};

[[nodiscard]] std::string_view measure_state_name(MeasureState state) noexcept;
/// Reads a name written by measure_state_name(). @return false (and leaves @p state) for any other text.
[[nodiscard]] bool parse_measure_state(std::string_view name, MeasureState& state) noexcept;

struct Measurement final {
    MeasureState state{MeasureState::kPending};
    /// Space on disk (st_blocks * 512), hard links counted once.
    std::uint64_t bytes{0U};
    /// Files that would be removed (or entries: images, packages), when the probe counts them.
    std::uint64_t files{0U};
    /// Part of the space is shared (hard links to files outside, copy-on-write extents): cleaning frees "up to"
    /// bytes. Shown as such.
    bool upper_bound{false};
    /// The device of the file system the item is on (st_dev), 0 when it is not on one (a container engine).
    std::uint64_t device{0U};
    /// A short, user-facing explanation: "needs root", "docker is not running".
    std::string note;
    takt::Status status{takt::Status::kOk};

    /// @return true when the item has something to clean as far as the probe can tell.
    [[nodiscard]] bool has_content() const noexcept {
        return ((state == MeasureState::kMeasured) || (state == MeasureState::kPartial)) &&
               ((bytes != 0U) || (files != 0U));
    }
};

}  // namespace house::core

#endif  // HOUSE_CORE_MODEL_MEASUREMENT_HPP
