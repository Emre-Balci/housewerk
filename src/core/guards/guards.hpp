/// @file guards.hpp
/// @brief The engine's guards (docs/ARCHITECTURE.md, 6.2): what may never be deleted, whatever an item says.
///
/// The planner asks check_root() about every root of every plan, built-in or custom, before it records the root's
/// identity; nothing a handler returns bypasses it. A root is refused when:
/// - it is not an absolute normalized path (kUnsafePath), or the folder it is in no longer exists (kGone);
/// - it lies in a system tree where Housewerk never deletes (/etc, /usr, /boot, /dev, package databases, container
///   storage...), is a top-level folder or "/", or is a second-level folder of /home, /var, /opt, /srv, /mnt,
///   /media, /run, or a folder directly in /var/lib (kProtected);
/// - it is, or is above, a protected point: every account's home, each target user's XDG folders, ~/.local and
///   user folders (Downloads, Desktop...), every mount point (kProtected; emptying such a point is kTooBroad);
/// - it is at, below or above a path of the system policy (kPolicy);
/// - it is at or below an excluded path, or above one (kExcluded);
/// - it is on a file system that is not local (pseudo, network, foreign, an image, a container layer) (kForeignFs).
/// Every check runs on the path as spelled and again on its real path (the folders on the way resolved, see
/// platform::real_path_of), so a folder on the way that is a link cannot carry a delete into a protected place.

#ifndef HOUSE_CORE_GUARDS_GUARDS_HPP
#define HOUSE_CORE_GUARDS_GUARDS_HPP

#include <string>
#include <string_view>
#include <vector>

#include "core/guards/exclusions.hpp"
#include "core/guards/policy.hpp"
#include "core/model/context.hpp"
#include "core/model/plan.hpp"
#include "platform/mounts.hpp"
#include "platform/users.hpp"

namespace house::core {

/// What the guards are built from, once per run.
struct GuardInputs final {
    std::vector<platform::Mount> mounts;
    /// Every account: their homes are protected (a service's home under /var/lib is its data).
    std::vector<platform::Account> accounts;
    /// The users this run works for: their XDG folders and user folders are protected.
    std::vector<TargetUser> users;
    Policy policy;
    /// The exclusions of the system and of every target user, merged: excluding more is the safe side.
    Exclusions exclusions;
};

struct GuardDecision final {
    bool allowed{true};
    SkipReason reason{SkipReason::kProtected};
    /// A short, user-facing reason: "the home of ana", "inside /etc", "contains an excluded path".
    std::string detail;
};

class Guards final {
public:
    explicit Guards(GuardInputs inputs);

    /// @return whether @p path may be planned for @p action. Reads the file system only to resolve the path's
    ///         folders (real_path_of).
    [[nodiscard]] GuardDecision check_root(std::string_view path, RootAction action) const;

    /// The lexical part of check_root(), on @p path alone (no real path): for tests and for checking a custom item's
    ///         paths when it is loaded.
    [[nodiscard]] GuardDecision check_path(std::string_view path, RootAction action) const;

    /// @return true when the user's exclusions hide the item @p id.
    [[nodiscard]] bool excludes_item(std::string_view id) const noexcept {
        return inputs_.exclusions.excludes_item(id);
    }

    [[nodiscard]] const Policy& policy() const noexcept {
        return inputs_.policy;
    }

private:
    struct Point final {
        std::string path;
        std::string label;
    };

    void add_point(std::string_view path, std::string label);
    [[nodiscard]] GuardDecision check_policy(std::string_view path) const;
    [[nodiscard]] GuardDecision check_points(std::string_view path, RootAction action) const;
    [[nodiscard]] GuardDecision check_exclusions_and_mount(std::string_view path) const;

    GuardInputs inputs_;
    std::vector<Point> points_;
};

/// @return true when @p mount's file system may be walked and cleaned: a local or temporary one, or the overlay
///         that is the root of a container (Housewerk running inside one).
[[nodiscard]] bool is_cleanable_mount(const platform::Mount& mount) noexcept;

}  // namespace house::core

#endif  // HOUSE_CORE_GUARDS_GUARDS_HPP
