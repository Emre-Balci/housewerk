/// @file policy.hpp
/// @brief The system policy (/etc/housewerk/policy.json): what the administrator adds to the guards.
///
/// ```json
/// {
///   "schema": 1,
///   "protected": ["/srv/data", "/opt/*/state"],
///   "allowed_groups": ["safe", "developer", "personal", "system", "packages", "hidden"],
///   "unattended_groups": ["safe", "developer"],
///   "unattended_items": ["system.journal"]
/// }
/// ```
/// - `protected`: paths (wildcards in components) that nothing is deleted at, below or above.
/// - `allowed_groups`: the only groups that may be cleaned on this machine, by anyone; every group when absent.
/// - `unattended_groups`: what a non-interactive clean (`--yes` without a terminal, a schedule) may touch; `safe` and
///   `developer` when absent; only `safe`, `developer` and `personal` may be listed.
/// - `unattended_items`: more items (ids or base ids) a non-interactive clean may touch, such as system items.
///   Packages are never cleaned unattended unless named one by one: listing them here changes nothing.
/// The file must be a regular file owned by root and not writable by others (platform/trusted_file); one that is
/// not is refused, and the engine stops rather than run without the administrator's rules.

#ifndef HOUSE_CORE_GUARDS_POLICY_HPP
#define HOUSE_CORE_GUARDS_POLICY_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/item.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"

namespace house::core {

struct Policy final {
    static constexpr std::uint32_t kSchema{1U};
    static constexpr std::size_t kMaxEntries{1000U};
    static constexpr std::size_t kMaxFileBytes{std::size_t{1U} << 20U};

    std::vector<std::string> protected_paths;  ///< normalized patterns
    std::vector<Group> allowed_groups{kAllGroups.begin(), kAllGroups.end()};
    std::vector<Group> unattended_groups{Group::kSafe, Group::kDeveloper};
    std::vector<std::string> unattended_items;

    /// @return true when items of @p group may be cleaned at all on this machine.
    [[nodiscard]] bool allows_group(Group group) const noexcept;
    /// @return true when a non-interactive clean may clean @p item: an allowed group, and an unattended group or an
    ///         unattended item; never a package (those are named one by one) nor a reference item.
    [[nodiscard]] bool allows_unattended(const Item& item) const noexcept;
};

/// Parses policy JSON into @p policy (unchanged on failure). Unknown members are ignored, so a newer file still works.
/// @return kOk; kInvalidArgument (malformed, a relative or unusable path, an unknown group, a group not allowed in
///         unattended_groups, an invalid item id); kNotSupported for a newer schema; kResourceLimit for too many
///         entries.
[[nodiscard]] takt::Status parse_policy(std::string_view json, Policy& policy);

/// Reads <prefix>/etc/housewerk/policy.json into @p policy. @return kOk with the default policy when there is none;
///         the errors of parse_policy(); kPermissionDenied for a file root does not own alone.
[[nodiscard]] takt::Status read_policy(const platform::SystemRoots& roots, Policy& policy);

}  // namespace house::core

#endif  // HOUSE_CORE_GUARDS_POLICY_HPP
