#include "core/handlers/trash_handlers.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

#include "core/handlers/resolve.hpp"
#include "core/text.hpp"
#include "platform/fs_delete.hpp"
#include "platform/fs_walk.hpp"
#include "platform/mounts.hpp"
#include "platform/paths.hpp"
#include "platform/trash.hpp"
#include "platform/users.hpp"

namespace house::core {

namespace {

/// @return true when @p path exists and is a folder (not a link to one).
[[nodiscard]] bool is_folder(const std::string& path) {
    const takt::Result<platform::PathIdentity> identity{platform::identify_path(path)};
    return identity.has_value() && identity.value().folder;
}

void add_once(std::vector<std::string>& trashes, std::string folder) {
    if (std::find(trashes.begin(), trashes.end(), folder) == trashes.end()) {
        trashes.push_back(std::move(folder));
    }
}

}  // namespace

std::vector<std::string> find_trashes(const Item& item, const EngineContext& context) {
    std::vector<std::string> trashes{};
    const platform::UserEnvironment* const environment{environment_for(item, context)};
    if ((environment != nullptr) && !environment->data_home.empty()) {
        const std::string home{platform::join_path(environment->data_home, "Trash")};
        if (is_folder(home)) {
            add_once(trashes, home);
        }
    }
    if (context.catalog == nullptr) {
        return trashes;
    }
    const std::string uid{std::to_string(item.has_owner ? item.owner.uid : context.catalog->identity.effective_uid)};
    for (const platform::Mount& mount : context.catalog->mounts) {
        if (!platform::is_walkable(mount.kind)) {
            continue;
        }
        const std::string shared{platform::join_path(platform::join_path(mount.mount_point, ".Trash"), uid)};
        const std::string own{platform::join_path(mount.mount_point, ".Trash-" + uid)};
        if (platform::shared_trash_usable(mount.mount_point) && is_folder(shared)) {
            add_once(trashes, shared);
        } else if (is_folder(own)) {
            add_once(trashes, own);
        } else {
            // No trash of this user here.
        }
    }
    return trashes;
}

takt::Status TrashEmptyAction::validate(const Item& item) const {
    return (item.paths.empty() && item.action.parameters.all().empty()) ? takt::Status::kOk
                                                                        : takt::Status::kInvalidArgument;
}

Expected<ItemPlan> TrashEmptyAction::plan(const Item& item, const EngineContext& context) const {
    ItemPlan plan{};
    plan.item_id = item.id;
    constexpr std::array<std::string_view, 2U> kParts{"files", "info"};
    for (const std::string& trash : find_trashes(item, context)) {
        if (context.cancelled()) {
            return Expected<ItemPlan>::failure(takt::Status::kInterrupted);
        }
        // files/ and info/ are emptied and kept; what is not there is not planned.
        for (const std::string_view part : kParts) {
            const std::string folder{platform::join_path(trash, part)};
            if (!is_folder(folder)) {
                continue;
            }
            platform::WalkOptions walk{};
            walk.cancel = context.cancel;
            walk.include_root = false;
            platform::TreeStats stats{};
            // Without a size the plan says 0; the clean counts.
            static_cast<void>(platform::measure_tree(folder, walk, stats));
            PlannedRoot root{};
            root.path = folder;
            root.action = RootAction::kDeleteContents;
            root.bytes = stats.bytes;
            root.files = stats.files;
            plan.roots.push_back(std::move(root));
        }
        const std::string sizes{platform::join_path(trash, "directorysizes")};
        if (platform::identify_path(sizes).has_value()) {
            PlannedRoot root{};
            root.path = sizes;
            root.action = RootAction::kDelete;
            plan.roots.push_back(std::move(root));
        }
    }
    return Expected<ItemPlan>::success(std::move(plan));
}

takt::Status TrashProbe::validate(const Item& item) const {
    return (item.paths.empty() && item.probe.parameters.all().empty()) ? takt::Status::kOk
                                                                       : takt::Status::kInvalidArgument;
}

Measurement TrashProbe::measure(const Item& item, const EngineContext& context) const {
    Measurement measurement{};
    const std::vector<std::string> trashes{find_trashes(item, context)};
    if (trashes.empty()) {
        measurement.state = MeasureState::kAbsent;
        return measurement;
    }
    bool partial{false};
    for (const std::string& trash : trashes) {
        if (context.cancelled()) {
            measurement.state = MeasureState::kCancelled;
            return measurement;
        }
        const std::string files{platform::join_path(trash, "files")};
        if (!is_folder(files)) {
            continue;
        }
        platform::WalkOptions walk{};
        walk.cancel = context.cancel;
        walk.include_root = false;
        platform::TreeStats stats{};
        const takt::Status status{platform::measure_tree(files, walk, stats)};
        if (stats.cancelled) {
            measurement.state = MeasureState::kCancelled;
            return measurement;
        }
        partial = partial || !takt::is_ok(status) || !stats.complete();
        measurement.bytes += stats.bytes;
        measurement.files += stats.files;
        measurement.upper_bound = measurement.upper_bound || (stats.shared_bytes != 0U);
        if (measurement.device == 0U) {
            measurement.device = platform::device_of(files).value_or(0U);
        }
    }
    measurement.state = partial ? MeasureState::kPartial : MeasureState::kMeasured;
    if (partial) {
        measurement.note = std::string{tr("some of it could not be read")};
    }
    return measurement;
}

}  // namespace house::core
