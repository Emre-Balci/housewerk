/// @file context.hpp
/// @brief What providers and handlers are given: the facts of this machine and this run, looked up once.

#ifndef HOUSE_CORE_MODEL_CONTEXT_HPP
#define HOUSE_CORE_MODEL_CONTEXT_HPP

#include <atomic>
#include <cstdint>
#include <vector>

#include "platform/environment.hpp"
#include "platform/mounts.hpp"
#include "platform/system_roots.hpp"
#include "platform/users.hpp"

static_assert(std::atomic<bool>::is_always_lock_free);

namespace house::core {

class Guards;

/// An account whose own files this run measures and cleans.
struct TargetUser final {
    platform::Account account;
    platform::UserEnvironment environment;
};

/// What item providers build the catalog from (docs/ARCHITECTURE.md, 4.3).
struct CatalogContext final {
    platform::SystemRoots roots;
    platform::Identity identity;
    /// The accounts whose user-scoped items are made: the target user, the named ones, or every person (--all-users).
    std::vector<TargetUser> users;
    std::vector<platform::Mount> mounts;
    bool wsl{false};
    /// This is housewerk-light: providers that need what the light build lacks add nothing.
    bool light{false};
    /// The run's guards, for providers that check paths they are given (custom items); null in some tests.
    const Guards* guards{nullptr};
};

/// What handlers measure, plan and clean with.
struct EngineContext final {
    const CatalogContext* catalog{nullptr};
    /// Turns true when the user cancels; every loop of a handler checks it.
    const std::atomic<bool>* cancel{nullptr};
    /// Seconds since the epoch, from core/clock (fixed in tests), for ages and plan expiry.
    std::int64_t now_unix{0};
    bool dry_run{false};

    [[nodiscard]] bool cancelled() const noexcept {
        return (cancel != nullptr) && cancel->load(std::memory_order_relaxed);
    }
};

}  // namespace house::core

#endif  // HOUSE_CORE_MODEL_CONTEXT_HPP
