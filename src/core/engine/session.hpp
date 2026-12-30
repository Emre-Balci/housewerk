/// @file session.hpp
/// @brief Everything one run of Housewerk works with, gathered once (docs/ARCHITECTURE.md, 5.1 step 1): who runs it and
/// for
///        whom, the mounts, the system policy, the exclusions and custom items of the system and of every target
///        user, the registries, the guards and the items. The command line and the server open one each.

#ifndef HOUSE_CORE_ENGINE_SESSION_HPP
#define HOUSE_CORE_ENGINE_SESSION_HPP

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/catalog/item_json.hpp"
#include "core/guards/guards.hpp"
#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "core/registry/registry.hpp"
#include "core/store/locations.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"

static_assert(std::atomic<bool>::is_always_lock_free);

namespace house::core {

struct SessionOptions final {
    platform::SystemRoots roots;
    /// Accounts named by the user (--user): their items are made too. Needs root for anyone but oneself.
    std::vector<std::string> users;
    /// Every account of a person (--all-users). Needs root.
    bool all_users{false};
    /// housewerk-light: providers that need the full build add nothing.
    bool light{false};
    /// A custom-items file to use instead of the user's own (--custom-items=FILE); empty for the usual ones.
    std::string custom_items_file;
    /// Whether the process's own variables (XDG_*_HOME) shape its own account's folders; false in tests, so they
    /// never read the developer's real configuration.
    bool use_process_variables{true};
};

/// A problem that stops a session from opening, with a sentence for the user.
struct SessionError final {
    takt::Status status{takt::Status::kOk};
    std::string message;
};

class Session final {
public:
    /// Opens a session with @p registries, which already hold the handlers and the built-in providers (the caller
    /// registers them: core cannot see the catalog's or the features' code). Adds the custom-item providers, reads
    /// the system and the users, builds the guards and the items.
    /// @return the session; null with @p error set when it cannot open: a policy that is not root's alone, a named
    ///         user who does not exist, --user or --all-users without root, no mounts readable.
    [[nodiscard]] static std::unique_ptr<Session> open(Registries registries, const SessionOptions& options,
                                                       SessionError& error);

    [[nodiscard]] const Registries& registries() const noexcept {
        return registries_;
    }
    [[nodiscard]] const CatalogContext& catalog() const noexcept {
        return catalog_;
    }
    [[nodiscard]] const Guards& guards() const noexcept {
        return *guards_;
    }
    [[nodiscard]] const std::vector<Item>& items() const noexcept {
        return items_;
    }
    /// Problems met while loading (custom items left out, duplicate ids, unreadable files): for the user to see.
    [[nodiscard]] const std::vector<LoadIssue>& issues() const noexcept {
        return issues_;
    }
    /// Where this run keeps its settings, history and log: the system's as root, the user's otherwise.
    [[nodiscard]] const StoreLocations& locations() const noexcept {
        return locations_;
    }
    /// @return a context for the engine with @p cancel (may be null) and the current wall time.
    [[nodiscard]] EngineContext engine_context(const std::atomic<bool>* cancel) const noexcept;
    /// @return the index of the item @p id in items(), or items().size() when there is none.
    [[nodiscard]] std::size_t find_item(std::string_view id) const noexcept;

    Session() = default;
    ~Session() = default;
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    Session(Session&&) = delete;
    Session& operator=(Session&&) = delete;

private:
    Registries registries_;
    CatalogContext catalog_;
    std::unique_ptr<Guards> guards_;
    std::vector<Item> items_;
    std::vector<LoadIssue> issues_;
    StoreLocations locations_;
};

}  // namespace house::core

#endif  // HOUSE_CORE_ENGINE_SESSION_HPP
