#include "core/engine/cleaner.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <utility>

#include "core/engine/planner.hpp"
#include "core/engine/running.hpp"
#include "core/handlers/resolve.hpp"
#include "core/store/jsonc.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"
#include "platform/fs_delete.hpp"
#include "platform/mounts.hpp"
#include "platform/paths.hpp"
#include "platform/spawn.hpp"
#include "platform/trash.hpp"

namespace house::core {

namespace {

[[nodiscard]] int rank(const Outcome outcome) noexcept {
    int value{0};
    switch (outcome) {
        case Outcome::kFailed:
            value = 0;
            break;
        case Outcome::kPartial:
            value = 1;
            break;
        case Outcome::kSkipped:
            value = 2;
            break;
        case Outcome::kCancelled:
            value = 3;
            break;
        case Outcome::kCleaned:
            value = 4;
            break;
        case Outcome::kDryRun:
            value = 5;
            break;
        case Outcome::kNothingToDo:
            value = 6;
            break;
    }
    return value;
}

[[nodiscard]] const Item* find_item(const std::vector<Item>& items, const std::string& id) noexcept {
    const Item* found{nullptr};
    for (const Item& item : items) {
        if (item.id == id) {
            found = &item;
            break;
        }
    }
    return found;
}

/// Free space per file system touched, before and after.
class FreeSpace final {
public:
    /// Remembers the free space of the file system of @p root, the first time its device is seen.
    void before(const PlannedRoot& root) {
        if (spaces_.find(root.identity.device) == spaces_.end()) {
            const std::string folder{platform::parent_of(root.path)};
            const takt::Result<platform::Space> space{platform::space_of(folder)};
            if (space.has_value()) {
                spaces_.emplace(root.identity.device, Entry{folder, space.value().free});
            }
        }
    }

    /// @return the growth of free space of every file system remembered (a file system that shrank counts 0).
    [[nodiscard]] std::uint64_t freed() const noexcept {
        std::uint64_t total{0U};
        for (const auto& entry : spaces_) {
            const takt::Result<platform::Space> space{platform::space_of(entry.second.folder)};
            if (space.has_value() && (space.value().free > entry.second.free)) {
                total += space.value().free - entry.second.free;
            }
        }
        return total;
    }

private:
    struct Entry final {
        std::string folder;
        std::uint64_t free{0U};
    };
    std::map<std::uint64_t, Entry> spaces_;
};

void note(ItemResult& result, const std::string& message) {
    if (result.message.empty()) {
        result.message = message;
    }
}

/// Moves @p target to the trash of its file system: the owner's home trash when it is on the same file system, else
/// the trash at the top of its mount. Without @p item (in the per-user worker, which runs as the owner) the trash is
/// this process's own account's: the first, and only, user of its session.
[[nodiscard]] takt::Status trash_root(const PlannedRoot& root, const platform::DeleteTarget& target,
                                      const Item* const item, const EngineContext& context) {
    platform::TrashChoice choice{};
    choice.root_path = root.path;
    choice.root_device = root.identity.device;
    const platform::UserEnvironment* environment{nullptr};
    if (item != nullptr) {
        environment = environment_for(*item, context);
    } else if ((context.catalog != nullptr) && !context.catalog->users.empty()) {
        environment = &context.catalog->users.front().environment;
    } else {
        // No home trash: only a trash at the top of the mount can be used.
    }
    if ((environment != nullptr) && !environment->data_home.empty()) {
        choice.home_trash = platform::join_path(environment->data_home, "Trash");
        choice.home_device = platform::nearest_device(environment->data_home).value_or(0U);
    }
    const platform::Identity identity{(context.catalog != nullptr) ? context.catalog->identity : platform::Identity{}};
    choice.uid = ((item != nullptr) && item->has_owner) ? item->owner.uid : identity.effective_uid;
    const std::vector<platform::Mount> no_mounts{};
    const std::vector<platform::Mount>& mounts{(context.catalog != nullptr) ? context.catalog->mounts : no_mounts};
    const Expected<platform::TrashLocation> location{platform::choose_trash(
        choice, mounts, [](const std::string_view topdir) { return platform::shared_trash_usable(topdir); })};
    if (!location.has_value()) {
        return location.status();
    }
    std::string trashed_name{};
    return platform::move_to_trash(target, location.value(), context.now_unix, trashed_name);
}

/// Deletes, truncates or moves to the trash one root. Counts into @p result.
void clean_root(const PlannedRoot& root, const ItemPlan& plan, const Item* const item, const Guards& guards,
                const EngineContext& context, ItemResult& result) {
    const GuardDecision decision{guards.check_root(root.path, guarded_action(root.action))};
    if (!decision.allowed) {
        ++result.errors;
        note(result, fill(tr("{0}: refused ({1})"), {root.path, decision.detail}));
        return;
    }
    platform::DeleteTarget target{};
    target.path = root.path;
    target.identity = root.identity;
    target.keep_root = root.action == RootAction::kDeleteContents;
    takt::Status status{takt::Status::kOk};
    if (root.action == RootAction::kTruncate) {
        std::uint64_t freed{0U};
        status = platform::truncate_file(target, freed);
        result.removed_bytes += freed;
    } else if (root.action == RootAction::kTrash) {
        status = trash_root(root, target, item, context);
        if (takt::is_ok(status)) {
            // Moved, not freed: the space comes back when the trash is emptied.
            result.removed_bytes += root.bytes;
            result.files += (root.files != 0U) ? root.files : 1U;
        }
    } else {
        platform::WalkOptions walk{};
        walk.cancel = context.cancel;
        walk.keep_special = plan.keep_special;
        if (plan.min_age_seconds != 0U) {
            walk.newer_than = context.now_unix - static_cast<std::int64_t>(plan.min_age_seconds);
        }
        platform::DeleteStats stats{};
        status = platform::delete_tree(target, walk, stats);
        result.removed_bytes += stats.freed_bytes;
        result.files += stats.files;
        result.kept += stats.kept + stats.mounts;
        result.errors += stats.errors;
        if (stats.errors != 0U) {
            note(result, fill(tr("{0}: some entries could not be removed"), {root.path}));
        }
    }
    if (status == takt::Status::kAlreadyExists) {
        ++result.errors;
        note(result, fill(tr("{0}: replaced since the plan was made, left alone"), {root.path}));
    } else if (status == takt::Status::kNotFound) {
        // Gone already: nothing to do.
    } else if (status == takt::Status::kNotSupported) {
        ++result.errors;
        note(result, fill(tr("{0}: moving to the trash is not available yet"), {root.path}));
    } else if (!takt::is_ok(status) && (status != takt::Status::kInterrupted)) {
        ++result.errors;
        note(result, fill(tr("{0}: {1}"), {root.path, takt::to_string(status)}));
    } else {
        // Done, or cancelled (the summary says so).
    }
}

void run_command(const PlannedCommand& command, const EngineContext& context, ItemResult& result) {
    platform::SpawnOptions spawn{};
    spawn.arguments = command.arguments;
    // HOME and USER, for tools that find their caches through them (go, pnpm): in this process its own account's,
    // in the per-user worker the owner's (WorkerRunner sets them).
    spawn.environment =
        platform::sanitized_environment(platform::process_variables(), std::vector<std::string>{"HOME", "USER"});
    spawn.timeout = std::chrono::seconds{command.timeout_seconds};
    spawn.cancel = context.cancel;
    spawn.interruptible = command.interruptible;
    platform::SpawnResult outcome{};
    const takt::Status status{platform::run_program(spawn, outcome)};
    if (!takt::is_ok(status) || !outcome.succeeded()) {
        ++result.errors;
        note(result, fill(outcome.timed_out ? tr("{0}: took too long and was stopped") : tr("{0}: did not succeed"),
                          {command.arguments.front()}));
    }
}

[[nodiscard]] Outcome outcome_of(const ItemResult& result, const bool had_work, const bool cancelled) noexcept {
    Outcome outcome{Outcome::kCleaned};
    const bool did_something{(result.removed_bytes != 0U) || (result.files != 0U)};
    if (cancelled) {
        outcome = Outcome::kCancelled;
    } else if (!had_work) {
        outcome = Outcome::kNothingToDo;
    } else if (result.errors == 0U) {
        outcome = Outcome::kCleaned;
    } else {
        outcome = did_something ? Outcome::kPartial : Outcome::kFailed;
    }
    return outcome;
}

/// Says honestly what moving to the trash did, when the item had roots to move and nothing failed.
void note_trash(const ItemPlan& plan, ItemResult& result) {
    const bool moved{std::any_of(plan.roots.begin(), plan.roots.end(),
                                 [](const PlannedRoot& root) noexcept { return root.action == RootAction::kTrash; })};
    if (moved && (result.errors == 0U)) {
        note(result, std::string{tr("moved to the trash: the space is freed when the trash is emptied")});
    }
}

[[nodiscard]] ItemResult clean_item(const ItemPlan& plan, const Item* const item, const Registries& registries,
                                    const Guards& guards, const EngineContext& context, const bool dry_run,
                                    const CleanOptions& options, FreeSpace& space) {
    ItemResult result{};
    result.item_id = plan.item_id;
    const platform::Identity identity{(context.catalog != nullptr) ? context.catalog->identity : platform::Identity{}};
    if (item == nullptr) {
        result.outcome = Outcome::kFailed;
        result.message = std::string{tr("the item is no longer in the catalog")};
        return result;
    }
    if (context.cancelled()) {
        result.outcome = Outcome::kCancelled;
        return result;
    }
    if (!plan.has_work()) {
        result.outcome = Outcome::kNothingToDo;
        return result;
    }
    const std::vector<std::string> running{guard_programs_running(*item, context)};
    if (!running.empty()) {
        result.outcome = Outcome::kSkipped;
        result.message = fill(tr("{0} is running: close it and clean again"), {running.front()});
        return result;
    }
    if (dry_run) {
        result.outcome = Outcome::kDryRun;
        result.removed_bytes = plan.estimated_bytes;
        return result;
    }
    if (item->has_owner && identity.is_root() && (item->owner.uid != 0U)) {
        // Never root's credentials in a user's files: the worker runs as the owner.
        if (options.runner == nullptr) {
            result.outcome = Outcome::kSkipped;
            result.message = std::string{tr("another account's files are cleaned by a worker running as that account")};
            return result;
        }
        for (const PlannedRoot& root : plan.roots) {
            space.before(root);
        }
        return options.runner->run(*item, plan, context);
    }
    for (const PlannedRoot& root : plan.roots) {
        space.before(root);
    }
    result = carry_out(plan, item, guards, context);
    const ActionHandler* const action{registries.actions.find(item->action.id)};
    if ((action != nullptr) && !context.cancelled()) {
        const ItemResult extra{action->execute(*item, plan, context)};
        result.errors += extra.errors;
        result.removed_bytes += extra.removed_bytes;
        if (!extra.message.empty()) {
            note(result, extra.message);
        }
    }
    result.needs_restart = item->needs_restart_check;
    note_trash(plan, result);
    result.outcome = outcome_of(result, plan.has_work(), context.cancelled());
    return result;
}

}  // namespace

ItemResult carry_out(const ItemPlan& plan, const Item* const item, const Guards& guards, const EngineContext& context) {
    ItemResult result{};
    result.item_id = plan.item_id;
    for (const PlannedRoot& root : plan.roots) {
        if (context.cancelled()) {
            break;
        }
        clean_root(root, plan, item, guards, context, result);
    }
    for (const PlannedCommand& command : plan.commands) {
        if (context.cancelled() && command.interruptible) {
            break;
        }
        run_command(command, context, result);
    }
    for (const PlannedEdit& edit : plan.edits) {
        if (context.cancelled()) {
            break;
        }
        const takt::Status status{apply_jsonc_edit(edit.path, edit.key, edit.value)};
        if (takt::is_ok(status)) {
            ++result.files;
            note(result, fill(tr("{0} set to {1} in {2}"), {edit.key, edit.value, edit.path}));
        } else {
            ++result.errors;
            note(result, fill(tr("{0}: the setting could not be written ({1})"), {edit.path, takt::to_string(status)}));
        }
    }
    result.outcome = outcome_of(result, plan.has_work(), context.cancelled());
    return result;
}

void order_summary(Summary& summary) {
    std::stable_sort(summary.items.begin(), summary.items.end(),
                     [](const ItemResult& left, const ItemResult& right) noexcept {
                         const int left_rank{rank(left.outcome)};
                         const int right_rank{rank(right.outcome)};
                         bool before{left_rank < right_rank};
                         if (left_rank == right_rank) {
                             before = left.removed_bytes > right.removed_bytes;
                         }
                         return before;
                     });
}

takt::Status clean(const Plan& plan, const std::vector<Item>& items, const Registries& registries, const Guards& guards,
                   const EngineContext& context, const CleanOptions& options, Summary& summary) {
    if (plan.id.empty()) {
        return takt::Status::kInvalidArgument;
    }
    if (context.now_unix > plan.expires_unix) {
        return takt::Status::kTimeout;
    }
    Summary result{};
    result.dry_run = plan.dry_run;
    FreeSpace space{};
    for (const ItemPlan& item_plan : plan.items) {
        if (options.observer != nullptr) {
            options.observer->started(item_plan);
        }
        ItemResult item_result{clean_item(item_plan, find_item(items, item_plan.item_id), registries, guards, context,
                                          plan.dry_run, options, space)};
        result.removed_bytes += item_result.removed_bytes;
        if (options.observer != nullptr) {
            options.observer->finished(item_result);
        }
        result.items.push_back(std::move(item_result));
    }
    result.cancelled = context.cancelled();
    result.freed_bytes = plan.dry_run ? 0U : space.freed();
    order_summary(result);
    summary = std::move(result);
    return takt::Status::kOk;
}

}  // namespace house::core
