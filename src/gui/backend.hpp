/// @file backend.hpp
/// @brief What the window talks to (docs/ARCHITECTURE.md, 4.6): the engine in this process or in another one (root through
///        pkexec, another machine through ssh). Requests return at once; what they produce arrives as events, which the
///        window takes once per frame with poll(). The window's thread never touches a file, runs a program or waits.

#ifndef HOUSE_GUI_BACKEND_HPP
#define HOUSE_GUI_BACKEND_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/model/item.hpp"
#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"

namespace house::gui {

using RequestId = std::uint64_t;

enum class EventKind : std::uint8_t {
    kReady,            ///< the engine is open: `info` holds who it runs as
    kScanStarted,      ///< `items`: what the scan measures, in order
    kMeasured,         ///< `index` into the scan's items, `measurement`
    kScanDone,         ///< every item measured (or the scan cancelled: `cancelled`)
    kPlanReady,        ///< `plan`, made and kept by the engine: clean it by its id
    kSnapshotStarted,  ///< a clean takes a snapshot first (`message`: the program); it cannot be cancelled
    kSnapshotFailed,   ///< the snapshot failed, so nothing was cleaned; `message` says why. The plan is kept
    kItemStarted,      ///< a clean starts the item whose id is `message`
    kItemCleaned,      ///< `result` of one item while a clean runs
    kCleanDone,        ///< `summary`
    kError,            ///< `message`; for kReady's failure the engine is not usable
};

struct BackendInfo final {
    std::string label;  ///< "this computer", "root via pkexec", "server1 via ssh"
    std::uint32_t uid{0U};
    bool root{false};
    std::string host;
    /// The snapshot tool set up on the engine's machine ("snapper", "timeshift"), empty when none.
    std::string snapshot_tool;
    /// Its absolute path (empty when none).
    std::string snapshot_program;
};

struct Event final {
    EventKind kind{EventKind::kError};
    RequestId request{0U};
    std::size_t index{0U};
    BackendInfo info;
    std::vector<core::Item> items;
    core::Measurement measurement;
    core::Plan plan;
    core::ItemResult result;
    core::Summary summary;
    bool cancelled{false};
    std::string message;
};

struct ScanRequest final {
    std::vector<core::Group> groups;  ///< empty: every group
};

struct PlanRequest final {
    std::vector<std::string> item_ids;  ///< the ticked items
    bool dry_run{false};
    bool trash{false};
};

class Backend {
public:
    Backend() noexcept = default;
    virtual ~Backend() = default;
    Backend(const Backend&) = delete;
    Backend& operator=(const Backend&) = delete;
    Backend(Backend&&) = delete;
    Backend& operator=(Backend&&) = delete;

    [[nodiscard]] virtual RequestId scan(ScanRequest request) = 0;
    [[nodiscard]] virtual RequestId plan(PlanRequest request) = 0;
    /// Cleans the plan the engine made with @p plan_id (never a plan from the window). With @p snapshot, takes a
    /// snapshot first, as `housewerk clean --snapshot` does: only when the plan touches the system, and a snapshot
    /// that fails stops the clean (kSnapshotFailed; the plan stays usable). Not for a dry run.
    [[nodiscard]] virtual RequestId clean(std::string plan_id, bool snapshot) = 0;
    /// Asks the request @p id to stop; uninterruptible steps finish first.
    virtual void cancel(RequestId id) = 0;
    /// @return the events since the last call, in order. Never blocks.
    [[nodiscard]] virtual std::vector<Event> poll() = 0;
};

}  // namespace house::gui

#endif  // HOUSE_GUI_BACKEND_HPP
