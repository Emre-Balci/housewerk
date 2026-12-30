/// @file item_paths.hpp
/// @brief The paths of a catalog item expanded for its owner, shared by the tools that relate files to items (the
///        space explorer, list-all). Lexical: nothing is looked at on disk.

#ifndef HOUSE_CORE_MODEL_ITEM_PATHS_HPP
#define HOUSE_CORE_MODEL_ITEM_PATHS_HPP

#include <string>
#include <vector>

#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "platform/environment.hpp"
#include "platform/expected.hpp"

namespace house::core {

/// @return the environment the paths of @p item are expanded with: its owner's, or the first user's for an item with
///         no owner; null when its owner is not among @p users (or there is no user for an owned item).
[[nodiscard]] const platform::UserEnvironment* environment_for_item(const Item& item,
                                                                    const std::vector<TargetUser>& users) noexcept;

/// @return @p item's paths expanded for its owner (wildcards kept; a path that cannot be expanded is left out).
///         Empty when the owner is not among @p users. An item with no owner and no users is expanded with no
///         variables, so only its absolute paths remain.
[[nodiscard]] std::vector<std::string> expanded_item_paths(const Item& item, const std::vector<TargetUser>& users);

}  // namespace house::core

#endif  // HOUSE_CORE_MODEL_ITEM_PATHS_HPP
