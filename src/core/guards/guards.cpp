#include "core/guards/guards.hpp"

#include <array>
#include <cstddef>
#include <utility>

#include "core/guards/path_match.hpp"
#include "core/text.hpp"
#include "platform/expected.hpp"
#include "platform/fs_delete.hpp"
#include "platform/paths.hpp"

namespace house::core {

namespace {

/// Trees where Housewerk never deletes a file: the system, package databases, container and package storage (cleaned
/// through their own programs, never by removing files).
constexpr std::array<std::string_view, 22U> kSystemTrees{"/bin",
                                                         "/boot",
                                                         "/dev",
                                                         "/etc",
                                                         "/lib",
                                                         "/lib32",
                                                         "/lib64",
                                                         "/libx32",
                                                         "/proc",
                                                         "/sbin",
                                                         "/snap",
                                                         "/sys",
                                                         "/usr",
                                                         "/var/lib/dpkg",
                                                         "/var/lib/rpm",
                                                         "/var/lib/pacman",
                                                         "/var/lib/docker",
                                                         "/var/lib/containers",
                                                         "/var/lib/containerd",
                                                         "/var/lib/flatpak",
                                                         "/var/lib/snapd/snaps",
                                                         "/var/log/journal"};

/// Folders whose every direct child is protected as a whole (they are mount points, homes, a service's data).
constexpr std::array<std::string_view, 8U> kProtectedChildrenOf{"/home", "/media", "/mnt", "/opt",
                                                                "/run",  "/srv",   "/var", "/var/lib"};

[[nodiscard]] GuardDecision refuse(const SkipReason reason, std::string detail) {
    GuardDecision decision{};
    decision.allowed = false;
    decision.reason = reason;
    decision.detail = std::move(detail);
    return decision;
}

[[nodiscard]] GuardDecision check_system_layout(const std::string_view path) {
    GuardDecision decision{};
    const std::vector<std::string_view> components{guards_detail::split_components(path)};
    if (components.size() <= 1U) {
        decision = refuse(SkipReason::kProtected, (components.empty() ? std::string{tr("the root folder")}
                                                                      : std::string{tr("a top-level folder")}));
    }
    for (const std::string_view tree : kSystemTrees) {
        if (!decision.allowed) {
            break;
        }
        if (platform::is_inside(path, tree)) {
            decision = refuse(SkipReason::kProtected, fill(tr("inside {0}"), {tree}));
        }
    }
    for (const std::string_view folder : kProtectedChildrenOf) {
        if (!decision.allowed) {
            break;
        }
        if (platform::parent_of(path) == folder) {
            decision = refuse(SkipReason::kProtected, fill(tr("a folder directly in {0}"), {folder}));
        }
    }
    return decision;
}

}  // namespace

bool is_cleanable_mount(const platform::Mount& mount) noexcept {
    return platform::is_walkable(mount.kind) ||
           ((mount.kind == platform::FsKind::kOverlay) && (mount.mount_point == "/"));
}

Guards::Guards(GuardInputs inputs) : inputs_{std::move(inputs)} {
    for (const platform::Account& account : inputs_.accounts) {
        add_point(account.home, fill(tr("the home of {0}"), {account.name}));
    }
    for (const TargetUser& user : inputs_.users) {
        const platform::UserEnvironment& environment{user.environment};
        add_point(environment.home, fill(tr("the home of {0}"), {environment.user}));
        add_point(environment.config_home, fill(tr("the configuration folder of {0}"), {environment.user}));
        add_point(environment.cache_home, fill(tr("the cache folder of {0}"), {environment.user}));
        add_point(environment.data_home, fill(tr("the data folder of {0}"), {environment.user}));
        add_point(environment.state_home, fill(tr("the state folder of {0}"), {environment.user}));
        if (!environment.home.empty()) {
            add_point(platform::join_path(environment.home, ".local"), fill(tr("~/.local of {0}"), {environment.user}));
        }
        // The user folders of user-dirs.dirs: XDG_DOWNLOAD_DIR, XDG_DESKTOP_DIR...
        for (const auto& variable : environment.variables) {
            const std::string& name{variable.first};
            const bool user_folder{(name.size() > 8U) && (name.compare(0U, 4U, "XDG_") == 0) &&
                                   (name.compare(name.size() - 4U, 4U, "_DIR") == 0)};
            if (user_folder) {
                add_point(variable.second, fill(tr("a user folder of {0} ({1})"), {environment.user, name}));
            }
        }
    }
    for (const platform::Mount& mount : inputs_.mounts) {
        add_point(mount.mount_point, std::string{tr("a mount point")});
    }
}

void Guards::add_point(const std::string_view path, std::string label) {
    const Expected<std::string> normalized{platform::normalize_path(path)};
    if (normalized.has_value()) {
        points_.push_back(Point{normalized.value(), std::move(label)});
    }
}

GuardDecision Guards::check_policy(const std::string_view path) const {
    GuardDecision decision{};
    const std::vector<std::string_view> components{guards_detail::split_components(path)};
    for (const std::string& pattern : inputs_.policy.protected_paths) {
        const std::vector<std::string_view> protected_components{guards_detail::split_components(pattern)};
        if (guards_detail::at_or_below(protected_components, components) ||
            guards_detail::strictly_above(protected_components, components)) {
            decision = refuse(SkipReason::kPolicy, fill(tr("protected by the system policy ({0})"), {pattern}));
            break;
        }
    }
    return decision;
}

GuardDecision Guards::check_points(const std::string_view path, const RootAction action) const {
    GuardDecision decision{};
    for (const Point& point : points_) {
        if (point.path == path) {
            // The point itself is never deleted, nor emptied: a home, a cache folder as a whole, a mount point are
            // too broad to empty.
            decision = refuse((action == RootAction::kDeleteContents) ? SkipReason::kTooBroad : SkipReason::kProtected,
                              point.label);
            break;
        }
        if (platform::is_inside(point.path, path)) {
            decision = refuse(SkipReason::kProtected, fill(tr("contains {0}"), {point.label}));
            break;
        }
    }
    return decision;
}

GuardDecision Guards::check_exclusions_and_mount(const std::string_view path) const {
    GuardDecision decision{};
    const platform::Mount* const mount{platform::mount_of(inputs_.mounts, path)};
    if (inputs_.exclusions.excludes_path(path)) {
        decision = refuse(SkipReason::kExcluded, std::string{tr("excluded")});
    } else if (inputs_.exclusions.contains_excluded(path)) {
        decision = refuse(SkipReason::kExcluded, std::string{tr("contains an excluded path")});
    } else if (mount == nullptr) {
        decision = refuse(SkipReason::kForeignFs, std::string{tr("on no known file system")});
    } else if (!is_cleanable_mount(*mount)) {
        decision = refuse(SkipReason::kForeignFs, fill(tr("on a {0} file system"), {mount->type}));
    } else {
        // Allowed.
    }
    return decision;
}

GuardDecision Guards::check_path(const std::string_view path, const RootAction action) const {
    const Expected<std::string> normalized{platform::normalize_path(path)};
    if (!normalized.has_value() || (normalized.value() != path)) {
        return refuse(SkipReason::kUnsafePath, std::string{tr("not an absolute, normalized path")});
    }
    GuardDecision decision{check_system_layout(path)};
    if (decision.allowed) {
        decision = check_policy(path);
    }
    if (decision.allowed) {
        decision = check_points(path, action);
    }
    if (decision.allowed) {
        decision = check_exclusions_and_mount(path);
    }
    return decision;
}

GuardDecision Guards::check_root(const std::string_view path, const RootAction action) const {
    GuardDecision decision{check_path(path, action)};
    if (decision.allowed) {
        const Expected<std::string> real{platform::real_path_of(path)};
        if (real.status() == takt::Status::kNotFound) {
            decision = refuse(SkipReason::kGone, std::string{tr("its folder no longer exists")});
        } else if (!real.has_value()) {
            decision = refuse(SkipReason::kUnsafePath, std::string{tr("its folder cannot be resolved")});
        } else if (real.value() != path) {
            decision = check_path(real.value(), action);
            if (!decision.allowed) {
                decision.detail += fill(tr(" (through a link: {0})"), {real.value()});
            }
        } else {
            // The spelled path is the real one.
        }
    }
    return decision;
}

}  // namespace house::core
