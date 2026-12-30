/// @file planner.hpp
/// @brief Making the plan the user confirms (docs/ARCHITECTURE.md, 5.2).
///
/// For each ticked item the planner checks what does not depend on paths (a cleanable group the policy allows, the
/// non-interactive limits, root for system items, no running program of guard_process), asks the item's action for
/// its plan, and then, whatever the handler returned, passes **every root through the guards** and records its
/// identity itself (device, inode, type, change time). A root the guards refuse or that is gone becomes a Skipped
/// entry with the reason; a command whose program is not an absolute path is dropped the same way. Nothing is
/// changed on disk.

#ifndef HOUSE_CORE_ENGINE_PLANNER_HPP
#define HOUSE_CORE_ENGINE_PLANNER_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/guards/guards.hpp"
#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "core/model/plan.hpp"
#include "core/registry/registry.hpp"
#include "platform/expected.hpp"

namespace house::core {

struct PlanOptions final {
    /// false for a clean nobody watches (--yes without a terminal, a schedule): only what the policy allows
    /// unattended, and packages only when named.
    bool interactive{true};
    /// Ids the user named one by one (--item): the only way packages are cleaned without a person confirming.
    std::vector<std::string> named_items;
    bool dry_run{false};
    /// How long the plan may be used for a clean, from now.
    std::int64_t lifetime_seconds{3600};
    /// Move to the freedesktop.org trash instead of deleting: the roots an item that is `recyclable` would delete
    /// become RootAction::kTrash (what an item empties inside a folder, and the items that are not recyclable, are
    /// still deleted). Moving frees no space until the trash is emptied, and a file system without a trash (a network
    /// share) makes that root fail at clean time rather than delete it. A recyclable item with an age limit
    /// (`min_age_days`) cannot be moved as a whole without ignoring the limit, so its roots are skipped instead.
    bool use_trash{false};
    /// Delete for good the roots of the items that go to the trash unless told otherwise (Item::trash_first).
    bool no_trash{false};
};

/// Plans the items of @p items at the indexes @p ticked. Every ticked item gets an ItemPlan, with its skips when it
/// cannot be cleaned.
/// @return the plan; kSystemError when no plan id can be made (the random source failed).
[[nodiscard]] Expected<Plan> make_plan(const std::vector<Item>& items, const std::vector<std::size_t>& ticked,
                                       const Registries& registries, const Guards& guards, const EngineContext& context,
                                       const PlanOptions& options);

/// @return the root action to give the guards for a planned root: trash moves the root away, like delete.
[[nodiscard]] RootAction guarded_action(RootAction action) noexcept;

}  // namespace house::core

#endif  // HOUSE_CORE_ENGINE_PLANNER_HPP
