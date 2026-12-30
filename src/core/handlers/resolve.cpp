#include "core/handlers/resolve.hpp"

#include <fnmatch.h>

#include <algorithm>
#include <cstdint>
#include <set>
#include <utility>

#include "core/text.hpp"
#include "platform/expected.hpp"
#include "platform/fs_walk.hpp"
#include "platform/glob.hpp"
#include "platform/paths.hpp"

namespace house::core {

namespace {

/// Keeps the @p keep most recently modified of @p matches out of it, into @p skipped.
void keep_newest(std::vector<std::string>& matches, const std::uint32_t keep, std::vector<Skipped>& skipped) {
    std::vector<std::pair<std::int64_t, std::string>> dated{};
    for (std::string& match : matches) {
        const takt::Result<std::int64_t> time{platform::modification_time(match)};
        dated.emplace_back(time.value_or(0), std::move(match));
    }
    std::stable_sort(dated.begin(), dated.end(),
                     [](const auto& left, const auto& right) noexcept { return left.first > right.first; });
    matches.clear();
    for (std::size_t index{0U}; index < dated.size(); ++index) {
        if (index < keep) {
            skipped.push_back(
                Skipped{std::move(dated[index].second), SkipReason::kKeptNewest, std::string{tr("one of the newest")}});
        } else {
            matches.push_back(std::move(dated[index].second));
        }
    }
}

/// @return true when the last component of @p path matches one of @p patterns (fnmatch, hidden names included).
[[nodiscard]] bool skipped_name(const std::string& path, const std::vector<std::string>* const patterns) {
    bool skipped{false};
    if (patterns != nullptr) {
        const std::string name{platform::name_of(path)};
        for (const std::string& pattern : *patterns) {
            if (::fnmatch(pattern.c_str(), name.c_str(), 0) == 0) {
                skipped = true;
                break;
            }
        }
    }
    return skipped;
}

/// @return true when the delete action's own parameters leave @p path out: a skipped name (a service's private
///         folder: not reported, it is by design), or with owner-only someone else's entry in a shared folder.
[[nodiscard]] bool left_out(const Item& item, const std::string& path) {
    bool out{skipped_name(path, item.action.parameters.list("skip"))};
    if (!out && action_flag(item, "owner-only")) {
        out = !item.has_owner || (platform::owner_of(path).value_or(item.owner.uid + 1U) != item.owner.uid);
    }
    return out;
}

}  // namespace

bool is_action_flag(const Parameters& parameters, const std::string_view name) {
    const std::string* const value{parameters.text(name)};
    return !parameters.has(name) || ((value != nullptr) && ((*value == "true") || (*value == "false")));
}

bool action_flag(const Item& item, const std::string_view name) {
    const std::string* const value{item.action.parameters.text(name)};
    return (value != nullptr) && (*value == "true");
}

const platform::UserEnvironment* environment_for(const Item& item, const EngineContext& context) {
    // Never destroyed: a worker thread may still use it while the program exits.
    static const platform::UserEnvironment& system_environment{*new platform::UserEnvironment{}};
    const platform::UserEnvironment* environment{item.has_owner ? nullptr : &system_environment};
    if (item.has_owner && (context.catalog != nullptr)) {
        for (const TargetUser& user : context.catalog->users) {
            if (user.account.uid == item.owner.uid) {
                environment = &user.environment;
                break;
            }
        }
    }
    return environment;
}

bool is_item_path(const std::string& path) noexcept {
    return !path.empty() && ((path.front() == '/') || (path.front() == '~') || (path.front() == '$'));
}

ResolvedPaths resolve_paths(const Item& item, const EngineContext& context) {
    ResolvedPaths resolved{};
    const platform::UserEnvironment* const environment{environment_for(item, context)};
    if (environment == nullptr) {
        resolved.errors = true;
        resolved.skipped.push_back(
            Skipped{{}, SkipReason::kError, std::string{tr("the item's owner is not among this run's users")}});
        return resolved;
    }
    std::set<std::string, std::less<>> seen{};
    for (const std::string& pattern : item.paths) {
        const Expected<std::string> expanded{platform::expand_path(pattern, *environment)};
        if (!expanded.has_value()) {
            // An unset variable means the program is not configured here: nothing to find, not an error.
            if (expanded.status() != takt::Status::kNotFound) {
                resolved.errors = true;
                resolved.skipped.push_back(
                    Skipped{pattern, SkipReason::kUnsafePath, std::string{tr("cannot be expanded")}});
            }
            continue;
        }
        Expected<std::vector<std::string>> globbed{platform::expand_glob(expanded.value())};
        if (!globbed.has_value()) {
            if (globbed.status() != takt::Status::kNotFound) {
                resolved.errors = true;
                resolved.skipped.push_back(
                    Skipped{expanded.value(), SkipReason::kError, std::string{tr("cannot be listed")}});
            }
            continue;
        }
        std::vector<std::string> matches{};
        for (std::string& match : globbed.take()) {
            if (!left_out(item, match)) {
                matches.push_back(std::move(match));
            }
        }
        if (item.keep_newest != 0U) {
            keep_newest(matches, item.keep_newest, resolved.skipped);
        }
        for (std::string& match : matches) {
            if (seen.insert(match).second) {
                resolved.matches.push_back(std::move(match));
            }
        }
    }
    return resolved;
}

}  // namespace house::core
