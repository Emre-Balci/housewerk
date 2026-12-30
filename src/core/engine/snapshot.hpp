/// @file snapshot.hpp
/// @brief A snapshot of the system before cleaning it (docs/ARCHITECTURE.md, 5.4), the counterpart of DiskCleaner's restore
///        point: offered when snapper (with a "root" configuration) or Timeshift is set up, never assumed.

#ifndef HOUSE_CORE_ENGINE_SNAPSHOT_HPP
#define HOUSE_CORE_ENGINE_SNAPSHOT_HPP

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/item.hpp"
#include "core/model/plan.hpp"
#include "platform/spawn.hpp"
#include "takt/core/status.hpp"

namespace house::core {

enum class SnapshotTool : std::uint8_t { kNone, kSnapper, kTimeshift };

struct SnapshotSetup final {
    SnapshotTool tool{SnapshotTool::kNone};
    std::string program;  ///< its absolute path
};

/// @return the snapshot tool set up here: snapper when it has a "root" configuration, else Timeshift when installed,
///         else none. Programs are looked for in @p search_path.
[[nodiscard]] SnapshotSetup find_snapshot_tool(const std::string& search_path = std::string{platform::kSafePath});

/// @return "snapper", "timeshift", or "" for none: the names the server and the window show.
[[nodiscard]] std::string_view snapshot_tool_name(SnapshotTool tool) noexcept;

/// @return the ids of @p items whose scope is the system: what plan_touches_system() looks for.
[[nodiscard]] std::vector<std::string> system_item_ids(const std::vector<Item>& items);

/// @return the command that takes a snapshot named @p description with @p setup's tool.
[[nodiscard]] std::vector<std::string> snapshot_command(const SnapshotSetup& setup, std::string_view description);

/// @return true when @p plan has work on the system (an item with roots or commands outside every home): what a
///         snapshot is for.
[[nodiscard]] bool plan_touches_system(const Plan& plan, const std::vector<std::string>& system_item_ids);

/// Takes the snapshot (uninterruptible: a half-taken snapshot helps nobody; 30 minutes at most).
/// @return kOk; kNotFound without a tool; kSystemError when the tool failed (@p message says what it printed).
[[nodiscard]] takt::Status take_snapshot(const SnapshotSetup& setup, std::string_view description,
                                         std::string& message);

}  // namespace house::core

#endif  // HOUSE_CORE_ENGINE_SNAPSHOT_HPP
