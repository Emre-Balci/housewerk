/// @file resolve.hpp
/// @brief An item's paths as files: expanded for its owner, wildcards matched, the newest entries kept.

#ifndef HOUSE_CORE_HANDLERS_RESOLVE_HPP
#define HOUSE_CORE_HANDLERS_RESOLVE_HPP

#include <string>
#include <string_view>
#include <vector>

#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "core/model/plan.hpp"
#include "platform/environment.hpp"

namespace house::core {

struct ResolvedPaths final {
    /// Existing paths, normalized, each once, in the order of the item's patterns.
    std::vector<std::string> matches;
    /// What was left out on purpose (the newest entries kept) or could not be resolved.
    std::vector<Skipped> skipped;
    /// A pattern could not be expanded or matched (not merely: matched nothing).
    bool errors{false};
};

/// @return the environment the item's paths are expanded in: its owner's (from the context's target users), or for a
///         system item one without a home (so `~` finds nothing). Null when the owner is not a target user.
[[nodiscard]] const platform::UserEnvironment* environment_for(const Item& item, const EngineContext& context);

/// Expands each of @p item's paths for its owner, matches wildcards (platform::expand_glob: never through a link, `**`
/// on one file system), and, when the item keeps its newest entries, leaves out the item.keep_newest most recently
/// modified matches of each pattern (reported as kept-newest). Matches the action's `skip` names or, with
/// `owner-only`, entries the owner does not own are left out too, so the size and the plan agree.
[[nodiscard]] ResolvedPaths resolve_paths(const Item& item, const EngineContext& context);

/// @return true when the action parameter @p name of @p item is "true".
[[nodiscard]] bool action_flag(const Item& item, std::string_view name);
/// @return true when the parameter @p name is absent, or exactly "true" or "false".
[[nodiscard]] bool is_action_flag(const Parameters& parameters, std::string_view name);

/// @return true when @p path is written as an item path may be: absolute, or starting with `~` or a variable.
[[nodiscard]] bool is_item_path(const std::string& path) noexcept;

}  // namespace house::core

#endif  // HOUSE_CORE_HANDLERS_RESOLVE_HPP
