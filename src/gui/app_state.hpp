/// @file app_state.hpp
/// @brief What the window shows, updated from the backend's events on the UI thread. No ImGui here, so it is tested
///        without a display; panels read it and send requests through the backend.

#ifndef HOUSE_GUI_APP_STATE_HPP
#define HOUSE_GUI_APP_STATE_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "core/model/item.hpp"
#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "gui/backend.hpp"

namespace house::gui {

enum class EngineState : std::uint8_t {
    kOpening,  ///< the backend opens the engine
    kReady,
    kFailed,  ///< it could not: `engine_message` says why
};

/// One row of the cleaner list.
struct Row final {
    core::Item item;
    core::Measurement measurement;
    bool ticked{false};
};

class AppState final {
public:
    /// Applies one event of the backend.
    void apply(const Event& event);

    /// A clean was requested as @p request: forgets what the last one showed.
    void begin_clean(RequestId request);

    /// The ids of the ticked rows that have something to clean.
    [[nodiscard]] std::vector<std::string> ticked_ids() const;
    /// The total size of the ticked rows that count in the total.
    [[nodiscard]] std::uint64_t ticked_bytes() const noexcept;

    EngineState engine{EngineState::kOpening};
    std::string engine_message;
    BackendInfo info;
    std::vector<Row> rows;
    RequestId scan{0U};  ///< the running scan, 0 when none
    RequestId planning{0U};
    RequestId cleaning{0U};
    bool has_plan{false};
    core::Plan plan;
    bool has_summary{false};
    core::Summary summary;
    std::vector<core::ItemResult> cleaned;  ///< results of the running clean, as they come
    std::string current_item;               ///< the id of the item the running clean works on, empty before the first
    bool snapshotting{false};               ///< the running clean is taking its snapshot first
    bool snapshot_taken{false};             ///< the last clean took one (for the summary's notes)
    std::string last_error;

private:
    void apply_error(const Event& event);
};

}  // namespace house::gui

#endif  // HOUSE_GUI_APP_STATE_HPP
