/// @file item.hpp
/// @brief Item: one row of the cleaner, one thing that can be measured and cleaned (docs/ARCHITECTURE.md, 4.1).
///
/// An item says what it is (id, name, description), how safe it is (its group), whose files it touches (its scope
/// and owner), how it is measured (its probe) and cleaned (its action), and the options that shape deletion. It
/// holds no state of a scan: sizes are a Measurement, decisions a Plan.

#ifndef HOUSE_CORE_MODEL_ITEM_HPP
#define HOUSE_CORE_MODEL_ITEM_HPP

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "takt/core/status.hpp"

namespace house::core {

/// The safety tier of an item. A fixed set, because rules depend on it: which groups need root, which a scheduled
/// clean may touch, which are never cleaned. New groupings are tags, not groups.
enum class Group : std::uint8_t {
    kSafe,       ///< caches and leftovers that come back by themselves; ticked by default where sensible
    kDeveloper,  ///< build output, package caches of development tools: they come back, but slowly
    kPersonal,   ///< the user's own data (downloads, trash, browser history): never ticked by default
    kSystem,     ///< files of the system (logs, package caches); needs root
    kPackages,   ///< programs and packages, removed only when named one by one
    kHidden,     ///< what only root can see (other users' trash, core dumps); needs root
    kReference,  ///< shown for information (the size of /home), never cleaned
};

inline constexpr std::array<Group, 7U> kAllGroups{Group::kSafe,     Group::kDeveloper, Group::kPersonal, Group::kSystem,
                                                  Group::kPackages, Group::kHidden,    Group::kReference};

/// @return the name used in JSON, settings and the command line: "safe", "developer", ...
[[nodiscard]] std::string_view group_name(Group group) noexcept;
/// @return kOk and @p group for a name of group_name(); kInvalidArgument otherwise (@p group unchanged).
[[nodiscard]] takt::Status parse_group(std::string_view name, Group& group) noexcept;
/// @return true for the groups whose items need root to measure or clean.
[[nodiscard]] bool group_needs_root(Group group) noexcept;
/// @return false for kReference, whose items are never cleaned.
[[nodiscard]] bool group_is_cleanable(Group group) noexcept;

/// Whose files an item touches.
enum class Scope : std::uint8_t {
    kUser,    ///< files of one account, measured and cleaned with that account's credentials
    kSystem,  ///< files of the system, which need root
};

[[nodiscard]] std::string_view scope_name(Scope scope) noexcept;
/// @return the scope an item of @p group has unless it says otherwise: system for the groups that need root and for
///         reference items (which describe the machine), user for the rest.
[[nodiscard]] Scope default_scope(Group group) noexcept;
[[nodiscard]] takt::Status parse_scope(std::string_view name, Scope& scope) noexcept;

/// The parameters of an action or a probe: named values, each a list of strings ("command": the arguments of a
/// program; "unit": one word). The meaning belongs to the handler, which checks them in validate().
class Parameters final {
public:
    void set(std::string key, std::string value);
    void set_list(std::string key, std::vector<std::string> values);

    [[nodiscard]] bool has(std::string_view key) const noexcept;
    /// @return the value of @p key when it has exactly one; nullptr otherwise.
    [[nodiscard]] const std::string* text(std::string_view key) const noexcept;
    /// @return the values of @p key; nullptr when it is not set.
    [[nodiscard]] const std::vector<std::string>* list(std::string_view key) const noexcept;
    [[nodiscard]] const std::map<std::string, std::vector<std::string>, std::less<>>& all() const noexcept {
        return values_;
    }
    [[nodiscard]] bool operator==(const Parameters& other) const noexcept {
        return values_ == other.values_;
    }

private:
    std::map<std::string, std::vector<std::string>, std::less<>> values_;
};

/// Which handler measures or cleans an item, and with what.
struct HandlerRef final {
    std::string id;  ///< a handler of the registry: "delete", "size", "run"...
    Parameters parameters;
};

/// The account whose files a user-scoped item touches. Providers make one item per target user, with the account's
/// name as the id's instance ("user.cache.thumbnails@ana").
struct ItemOwner final {
    std::string user;
    std::uint32_t uid{0U};
    std::uint32_t gid{0U};
    std::string home;  ///< absolute, normalized
};

struct Item final {
    /// Stable key of ticks, exclusions (`item:<id>`) and history: see is_valid_item_id().
    std::string id;
    std::string name;
    /// What it is, what cleaning does, what comes back.
    std::string description;
    Group group{Group::kSafe};
    Scope scope{Scope::kUser};
    /// Free-form, lower case: "browser", "container", "ai", "wsl"...
    std::vector<std::string> tags;
    HandlerRef action;
    HandlerRef probe;
    /// The paths the item is about, as written: `~`, `$HOME`, `${XDG_CACHE_HOME}`, `*`, `?` and `**` are expanded
    /// for the owner when planning.
    std::vector<std::string> paths;
    /// Only files older than this many days (both mtime and ctime) are deleted; 0 for no limit.
    std::uint32_t min_age_days{0U};
    /// The newest this many entries of each path are kept; 0 keeps none.
    std::uint32_t keep_newest{0U};
    /// Program names that must not run while the item is cleaned (a browser's cache while the browser runs).
    std::vector<std::string> guard_process;
    bool checked_by_default{false};
    /// The user's own files, which may go to the trash instead of being deleted.
    bool recyclable{false};
    /// A recyclable item whose files go to the trash unless the user asks to delete them for good (the finder's
    /// items: a file the user picked out of their own folders, not a cache that comes back).
    bool trash_first{false};
    /// false for items whose size is already part of another item's, so the total does not count it twice.
    bool count_in_total{true};
    /// Cleaning may leave a program that needs a restart (a cache it keeps open): the result says so.
    bool needs_restart_check{false};
    /// Set for user-scoped items made for one account.
    bool has_owner{false};
    ItemOwner owner;
    /// The provider that made the item, and its place in that provider's list: the display order.
    std::string provider;
    std::uint32_t order{0U};

    [[nodiscard]] bool has_tag(std::string_view tag) const noexcept;
};

/// The longest item id accepted, instance included.
inline constexpr std::size_t kMaxItemIdLength{256U};

/// An item id is a base and an optional instance: `base[@instance]`. The base is lower-case letters, digits and
/// `.`, `-`, `_`, starting with a letter or a digit, with no empty part between dots (`user.cache.thumbnails`). The
/// instance, after one `@`, is any printable text without spaces or another `@` (`@ana`, `@/var/lib/docker`).
[[nodiscard]] bool is_valid_item_id(std::string_view id) noexcept;
/// @return the id without its instance: "user.cache.thumbnails" for "user.cache.thumbnails@ana".
[[nodiscard]] std::string_view item_base_id(std::string_view id) noexcept;

/// A handler id: lower-case letters, digits and `-`, starting with a letter, at most 64 characters.
[[nodiscard]] bool is_valid_handler_id(std::string_view id) noexcept;

/// Checks what every item must satisfy whatever its handlers: a valid id, a name, valid action and probe ids, tags
/// in lower case, the action "none" exactly for the reference group, and an owner with an absolute home when
/// has_owner is set. The handlers check the rest (their parameters, the paths) in validate().
/// @return kOk or kInvalidArgument.
[[nodiscard]] takt::Status check_item_shape(const Item& item) noexcept;

/// The action id of items that are only measured, never cleaned (the reference group).
inline constexpr std::string_view kNoAction{"none"};

}  // namespace house::core

#endif  // HOUSE_CORE_MODEL_ITEM_HPP
