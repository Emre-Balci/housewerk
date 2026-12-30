/// @file cleaner.hpp
/// @brief Carrying out a confirmed plan (docs/ARCHITECTURE.md, 5.3).
///
/// Items run one after another. For each: a program of guard_process that started since planning skips it; a dry
/// run changes nothing; an item of another account, when running as root, goes to the UserRunner (Housewerk's worker
/// under that account's credentials) and is skipped when there is none: root's credentials never delete a user's
/// files. Otherwise each root is checked by the guards again and handed to the platform walker, which deletes only
/// if the root still has the identity recorded in the plan; then the commands run (a sanitised environment, their
/// own process group, a timeout, the cancel flag unless the step is uninterruptible), then the action's execute().
/// Freed space is the growth of free space (statvfs) of each file system touched, so files still held open by a
/// program are not counted as freed.

#ifndef HOUSE_CORE_ENGINE_CLEANER_HPP
#define HOUSE_CORE_ENGINE_CLEANER_HPP

#include <vector>

#include "core/guards/guards.hpp"
#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "core/registry/registry.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// Cleans one item as its owner: Housewerk's per-user worker.
class UserRunner {
public:
    UserRunner() noexcept = default;
    virtual ~UserRunner() = default;
    UserRunner(const UserRunner&) = delete;
    UserRunner& operator=(const UserRunner&) = delete;
    UserRunner(UserRunner&&) = delete;
    UserRunner& operator=(UserRunner&&) = delete;

    [[nodiscard]] virtual ItemResult run(const Item& item, const ItemPlan& plan, const EngineContext& context) = 0;
};

/// Hears the progress of a clean, on the cleaning thread.
class CleanObserver {
public:
    CleanObserver() noexcept = default;
    virtual ~CleanObserver() = default;
    CleanObserver(const CleanObserver&) = delete;
    CleanObserver& operator=(const CleanObserver&) = delete;
    CleanObserver(CleanObserver&&) = delete;
    CleanObserver& operator=(CleanObserver&&) = delete;

    virtual void started(const ItemPlan& plan) = 0;
    virtual void finished(const ItemResult& result) = 0;
};

struct CleanOptions final {
    /// Cleans items of other accounts when running as root; null: they are skipped.
    UserRunner* runner{nullptr};
    CleanObserver* observer{nullptr};
};

/// Carries out @p plan, whose items are found in @p items by id.
/// @return kOk with @p summary filled (ordered by order_summary()); kTimeout when the plan has expired (nothing is
///         done); kInvalidArgument when the plan has no id.
[[nodiscard]] takt::Status clean(const Plan& plan, const std::vector<Item>& items, const Registries& registries,
                                 const Guards& guards, const EngineContext& context, const CleanOptions& options,
                                 Summary& summary);

/// Deletes the roots of @p plan (each checked by @p guards again, then by its identity in the walker) and runs its
/// commands, in this process with its own credentials. What clean() does for one item after its checks, and what
/// the per-user worker does after receiving a plan. @p item (null in the worker) chooses the home trash of a root
/// moved to the trash. The outcome counts only roots and commands.
[[nodiscard]] ItemResult carry_out(const ItemPlan& plan, const Item* item, const Guards& guards,
                                   const EngineContext& context);

/// Orders results for the user: what needs attention first (failed, partial, skipped), then cancelled, then what was
/// cleaned (most space first), dry runs, and items with nothing to do. Stable within each kind.
void order_summary(Summary& summary);

}  // namespace house::core

#endif  // HOUSE_CORE_ENGINE_CLEANER_HPP
