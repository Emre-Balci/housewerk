/// @file registry.hpp
/// @brief Registry<Handler>: handlers by id, in the order they were added; and Registries, one of each kind.
///
/// Registration is explicit: each front end calls the registration functions (register_builtin_handlers, the
/// catalog's providers, and the generated register_feature_extensions) at start-up, before any scan. There is no
/// self-registration through static constructors. After start-up the registries are only read, from any thread.

#ifndef HOUSE_CORE_REGISTRY_REGISTRY_HPP
#define HOUSE_CORE_REGISTRY_REGISTRY_HPP

#include <cstddef>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "core/model/item.hpp"
#include "core/registry/handlers.hpp"
#include "takt/core/assert.hpp"
#include "takt/core/status.hpp"

namespace house::core {

template <typename Handler>
class Registry final {
public:
    /// The most handlers of one kind: far more than Housewerk has; reaching it is a programming error.
    static constexpr std::size_t kMaxHandlers{1024U};

    /// Adds @p handler. @return kOk; kInvalidArgument for a null handler or an invalid id; kAlreadyExists when a
    /// handler has the same id (the first stays); kResourceLimit past kMaxHandlers.
    [[nodiscard]] takt::Status add(std::unique_ptr<Handler> handler) {
        takt::Status status{takt::Status::kOk};
        if ((handler == nullptr) || !is_valid_handler_id(handler->id())) {
            status = takt::Status::kInvalidArgument;
        } else if (find(handler->id()) != nullptr) {
            status = takt::Status::kAlreadyExists;
        } else if (handlers_.size() >= kMaxHandlers) {
            status = takt::Status::kResourceLimit;
        } else {
            handlers_.push_back(std::move(handler));
        }
        return status;
    }

    /// @return the handler with @p id, or nullptr.
    [[nodiscard]] const Handler* find(const std::string_view id) const noexcept {
        const Handler* found{nullptr};
        for (const std::unique_ptr<Handler>& handler : handlers_) {
            if (handler->id() == id) {
                found = handler.get();
                break;
            }
        }
        return found;
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return handlers_.size();
    }

    /// @return the handler added @p index-th. @pre index < size()
    [[nodiscard]] const Handler& get(const std::size_t index) const noexcept {
        TAKT_ASSERT(index < handlers_.size());
        return *handlers_[index];
    }

private:
    std::vector<std::unique_ptr<Handler>> handlers_;
};

using ActionRegistry = Registry<ActionHandler>;
using ProbeRegistry = Registry<ProbeHandler>;
using ProviderRegistry = Registry<ItemProvider>;

/// Every registry the engine reads. Providers run in the order they were added, which is the display order within
/// a group.
struct Registries final {
    ActionRegistry actions;
    ProbeRegistry probes;
    ProviderRegistry providers;
};

/// Implemented by the file that cmake/Features.cmake generates for each front end: calls register_<name>_extensions
/// of every feature declared with EXTENDS_ENGINE, in the listed order. @return the first failure, or kOk.
[[nodiscard]] takt::Status register_feature_extensions(Registries& context) noexcept;

/// Builds every provider's items for @p context, in the providers' order; their problems go to @p issues.
[[nodiscard]] std::vector<Item> provide_items(const ProviderRegistry& providers, const CatalogContext& context,
                                              std::vector<LoadIssue>& issues);

}  // namespace house::core

#endif  // HOUSE_CORE_REGISTRY_REGISTRY_HPP
