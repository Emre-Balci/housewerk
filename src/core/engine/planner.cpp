#include "core/engine/planner.hpp"

#include <algorithm>
#include <utility>

#include "core/engine/running.hpp"
#include "core/text.hpp"
#include "platform/fs_delete.hpp"
#include "platform/paths.hpp"
#include "platform/random.hpp"

namespace house::core {

namespace {

/// Bytes of randomness in a plan id: 128 bits.
constexpr std::size_t kPlanIdBytes{16U};
constexpr std::int64_t kSecondsPerDay{86400};

[[nodiscard]] Skipped skip(std::string path, const SkipReason reason, std::string detail) {
    return Skipped{std::move(path), reason, std::move(detail)};
}

[[nodiscard]] bool contains(const std::vector<std::string>& names, const std::string& name) noexcept {
    return std::find(names.begin(), names.end(), name) != names.end();
}

[[nodiscard]] std::string join(const std::vector<std::string>& names) {
    std::string text{};
    for (const std::string& name : names) {
        if (!text.empty()) {
            text += ", ";
        }
        text += name;
    }
    return text;
}

/// The checks of the item as a whole. @return true when it may be planned; otherwise @p plan holds the reason.
[[nodiscard]] bool item_allowed(const Item& item, const Guards& guards, const EngineContext& context,
                                const PlanOptions& options, ItemPlan& plan) {
    const platform::Identity identity{(context.catalog != nullptr) ? context.catalog->identity : platform::Identity{}};
    const bool needs_root{(item.scope == Scope::kSystem) || group_needs_root(item.group)};
    const bool someone_else{item.has_owner && (item.owner.uid != identity.effective_uid)};
    bool allowed{false};
    if (!group_is_cleanable(item.group)) {
        plan.skipped.push_back(
            skip({}, SkipReason::kNotPermitted, std::string{tr("shown for information, never cleaned")}));
    } else if (!guards.policy().allows_group(item.group)) {
        plan.skipped.push_back(
            skip({}, SkipReason::kPolicy, std::string{tr("the system policy does not allow this group")}));
    } else if (!options.interactive && (item.group == Group::kPackages) && !contains(options.named_items, item.id)) {
        plan.skipped.push_back(
            skip({}, SkipReason::kNotPermitted, std::string{tr("packages are removed only when named one by one")}));
    } else if (!options.interactive && (item.group != Group::kPackages) && !guards.policy().allows_unattended(item)) {
        plan.skipped.push_back(skip({}, SkipReason::kNotPermitted,
                                    std::string{tr("not allowed in a clean nobody confirms (see the system policy)")}));
    } else if ((needs_root || someone_else) && !identity.is_root()) {
        plan.skipped.push_back(
            skip({}, SkipReason::kNeedsRoot, std::string{needs_root ? tr("needs root") : tr("another user's files")}));
    } else {
        allowed = true;
    }
    if (allowed) {
        const std::vector<std::string> running{guard_programs_running(item, context)};
        if (!running.empty()) {
            plan.skipped.push_back(skip({}, SkipReason::kInUse, fill(tr("close {0} first"), {join(running)})));
            allowed = false;
        }
    }
    return allowed;
}

/// Applies the guards to the handler's roots and records their identities.
void guard_roots(ItemPlan& plan, const Guards& guards) {
    std::vector<PlannedRoot> kept{};
    for (PlannedRoot& root : plan.roots) {
        const GuardDecision decision{guards.check_root(root.path, guarded_action(root.action))};
        if (!decision.allowed) {
            plan.skipped.push_back(skip(root.path, decision.reason, decision.detail));
            continue;
        }
        const takt::Result<platform::PathIdentity> identity{platform::identify_path(root.path)};
        if (!identity.has_value()) {
            plan.skipped.push_back(
                skip(root.path, (identity.status() == takt::Status::kNotFound) ? SkipReason::kGone : SkipReason::kError,
                     std::string{tr("cannot be examined")}));
            continue;
        }
        root.identity = identity.value();
        if (((root.action == RootAction::kDeleteContents) && !root.identity.folder) ||
            ((root.action == RootAction::kTruncate) && root.identity.folder)) {
            plan.skipped.push_back(
                skip(root.path, SkipReason::kUnsafePath, std::string{tr("not the kind of entry the item expects")}));
            continue;
        }
        kept.push_back(std::move(root));
    }
    plan.roots = std::move(kept);
}

/// Makes the roots the item would delete into roots to move to the trash. With an age limit that cannot be kept when a
/// whole root moves, they are skipped instead: moving newer files than the item allows would be a surprise, and
/// deleting them for good when the user asked for the trash would be worse.
void use_trash_for_roots(const Item& item, ItemPlan& plan) {
    std::vector<PlannedRoot> kept{};
    for (PlannedRoot& root : plan.roots) {
        if (root.action != RootAction::kDelete) {
            kept.push_back(std::move(root));
        } else if (item.min_age_days != 0U) {
            plan.skipped.push_back(skip(root.path, SkipReason::kNotPermitted,
                                        std::string{tr("an age limit cannot be kept when moving to the trash")}));
        } else {
            root.action = RootAction::kTrash;
            kept.push_back(std::move(root));
        }
    }
    plan.roots = std::move(kept);
}

/// Keeps the commands whose program is an absolute, normalized path.
void check_commands(ItemPlan& plan) {
    std::vector<PlannedCommand> kept{};
    for (PlannedCommand& command : plan.commands) {
        const bool usable{!command.arguments.empty() &&
                          platform::normalize_path(command.arguments.front()).has_value() &&
                          (platform::normalize_path(command.arguments.front()).value() == command.arguments.front())};
        if (usable) {
            kept.push_back(std::move(command));
        } else {
            plan.skipped.push_back(skip(command.arguments.empty() ? std::string{} : command.arguments.front(),
                                        SkipReason::kUnsafePath,
                                        std::string{tr("a program not named by its absolute path")}));
        }
    }
    plan.commands = std::move(kept);
}

[[nodiscard]] ItemPlan plan_item(const Item& item, const Registries& registries, const Guards& guards,
                                 const EngineContext& context, const PlanOptions& options) {
    ItemPlan plan{};
    plan.item_id = item.id;
    if (!item_allowed(item, guards, context, options, plan)) {
        return plan;
    }
    const ActionHandler* const action{registries.actions.find(item.action.id)};
    if (action == nullptr) {
        plan.skipped.push_back(skip({}, SkipReason::kError, fill(tr("unknown action \"{0}\""), {item.action.id})));
        return plan;
    }
    Expected<ItemPlan> made{action->plan(item, context)};
    if (!made.has_value()) {
        plan.skipped.push_back(skip({},
                                    (made.status() == takt::Status::kNotFound) ? SkipReason::kGone : SkipReason::kError,
                                    std::string{tr("the action could not make a plan")}));
        return plan;
    }
    ItemPlan handler_plan{made.take()};
    for (Skipped& skipped : handler_plan.skipped) {
        plan.skipped.push_back(std::move(skipped));
    }
    plan.roots = std::move(handler_plan.roots);
    plan.commands = std::move(handler_plan.commands);
    plan.edits = std::move(handler_plan.edits);
    const bool trash{options.use_trash || (item.trash_first && !options.no_trash)};
    if (trash && item.recyclable) {
        use_trash_for_roots(item, plan);
    }
    plan.estimated_bytes = handler_plan.estimated_bytes;
    plan.keep_special = handler_plan.keep_special;
    // The engine decides the age limit from the item, not the handler.
    plan.min_age_seconds = static_cast<std::uint64_t>(item.min_age_days) * static_cast<std::uint64_t>(kSecondsPerDay);
    guard_roots(plan, guards);
    check_commands(plan);
    if (plan.estimated_bytes == 0U) {
        for (const PlannedRoot& root : plan.roots) {
            plan.estimated_bytes += root.bytes;
        }
    }
    return plan;
}

}  // namespace

RootAction guarded_action(const RootAction action) noexcept {
    return (action == RootAction::kTrash) ? RootAction::kDelete : action;
}

Expected<Plan> make_plan(const std::vector<Item>& items, const std::vector<std::size_t>& ticked,
                         const Registries& registries, const Guards& guards, const EngineContext& context,
                         const PlanOptions& options) {
    Expected<std::string> id{platform::random_hex(kPlanIdBytes)};
    if (!id.has_value()) {
        return Expected<Plan>::failure(id.status());
    }
    Plan plan{};
    plan.id = id.take();
    plan.created_unix = context.now_unix;
    plan.expires_unix = context.now_unix + options.lifetime_seconds;
    plan.dry_run = options.dry_run;
    for (const std::size_t index : ticked) {
        if (index >= items.size()) {
            continue;
        }
        if (context.cancelled()) {
            break;
        }
        plan.items.push_back(plan_item(items[index], registries, guards, context, options));
    }
    return Expected<Plan>::success(std::move(plan));
}

}  // namespace house::core
