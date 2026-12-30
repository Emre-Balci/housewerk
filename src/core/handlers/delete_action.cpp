#include "core/handlers/delete_action.hpp"

#include <cstdint>
#include <utility>

#include "core/handlers/resolve.hpp"
#include "platform/fs_walk.hpp"
#include "platform/paths.hpp"

namespace house::core {

namespace {

constexpr std::int64_t kSecondsPerDay{86400};
constexpr std::size_t kMaxSkipPatterns{64U};

}  // namespace

std::string_view DeleteAction::id() const noexcept {
    return contents_ ? std::string_view{"delete-contents"} : std::string_view{"delete"};
}

takt::Status DeleteAction::validate(const Item& item) const {
    const Parameters& parameters{item.action.parameters};
    const std::vector<std::string>* const skip{parameters.list("skip")};
    bool valid{!item.paths.empty() && is_action_flag(parameters, "keep-special") &&
               is_action_flag(parameters, "owner-only") &&
               (!parameters.has("skip") || ((skip != nullptr) && (skip->size() <= kMaxSkipPatterns)))};
    for (const auto& parameter : parameters.all()) {
        valid = valid && ((parameter.first == "skip") || (parameter.first == "keep-special") ||
                          (parameter.first == "owner-only"));
    }
    // owner-only needs an owner, which only user-scoped items have when they are made.
    valid = valid && (!action_flag(item, "owner-only") || (item.scope == Scope::kUser));
    for (const std::string& path : item.paths) {
        valid = valid && is_item_path(path);
    }
    return valid ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

Expected<ItemPlan> DeleteAction::plan(const Item& item, const EngineContext& context) const {
    ItemPlan plan{};
    plan.item_id = item.id;
    ResolvedPaths resolved{resolve_paths(item, context)};
    plan.skipped = std::move(resolved.skipped);
    plan.keep_special = action_flag(item, "keep-special");
    for (std::string& match : resolved.matches) {
        if (context.cancelled()) {
            return Expected<ItemPlan>::failure(takt::Status::kInterrupted);
        }
        platform::WalkOptions walk{};
        walk.cancel = context.cancel;
        walk.include_root = !contents_;
        if (item.min_age_days != 0U) {
            walk.newer_than = context.now_unix - (static_cast<std::int64_t>(item.min_age_days) * kSecondsPerDay);
        }
        platform::TreeStats stats{};
        // A match that cannot be measured is still planned: the guards and the walker decide about it.
        static_cast<void>(platform::measure_tree(match, walk, stats));
        PlannedRoot root{};
        root.path = std::move(match);
        root.action = contents_ ? RootAction::kDeleteContents : RootAction::kDelete;
        root.bytes = stats.bytes;
        root.files = stats.files;
        plan.roots.push_back(std::move(root));
    }
    return Expected<ItemPlan>::success(std::move(plan));
}

}  // namespace house::core
