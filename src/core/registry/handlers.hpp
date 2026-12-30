/// @file handlers.hpp
/// @brief The interfaces everything that grows plugs into (docs/ARCHITECTURE.md, 4.2 and 4.3): actions clean, probes
///        measure, providers make items.
///
/// The engine knows only these interfaces. A handler never deletes a file itself: its plan names the roots, and the
/// engine passes every root of every plan through its guards before the platform walker deletes it. A handler that
/// runs a program names the full command line in its plan, which the user confirms. So no handler can bypass the
/// safety rules.

#ifndef HOUSE_CORE_REGISTRY_HANDLERS_HPP
#define HOUSE_CORE_REGISTRY_HANDLERS_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/catalog/item_json.hpp"
#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "platform/expected.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// Cleans items: "delete", "delete-contents", "run", "trash-empty", "package-remove"...
class ActionHandler {
public:
    ActionHandler() noexcept = default;
    virtual ~ActionHandler() = default;
    ActionHandler(const ActionHandler&) = delete;
    ActionHandler& operator=(const ActionHandler&) = delete;
    ActionHandler(ActionHandler&&) = delete;
    ActionHandler& operator=(ActionHandler&&) = delete;

    /// A valid handler id (is_valid_handler_id), unique in the registry.
    [[nodiscard]] virtual std::string_view id() const noexcept = 0;

    /// Checks the item's action parameters and paths when the catalog is loaded. An invalid built-in item fails a
    /// unit test; an invalid custom item is dropped with a log line. @return kOk or kInvalidArgument.
    [[nodiscard]] virtual takt::Status validate(const Item& item) const = 0;

    /// Says what cleaning @p item would do: the roots to delete (with their identities), the programs to run, and
    /// what was left out. The engine then applies its guards to the roots. Changes nothing.
    [[nodiscard]] virtual Expected<ItemPlan> plan(const Item& item, const EngineContext& context) const = 0;

    /// Does the part of @p plan that is neither a root nor a command (the engine does those itself, after the
    /// guards): editing a setting, for instance. Most handlers have none and keep this default, which reports
    /// nothing to do.
    [[nodiscard]] virtual ItemResult execute(const Item& item, const ItemPlan& plan,
                                             const EngineContext& context) const;
};

/// Measures items: "size", "trash", "command-json", "docker-df", "package-size"...
class ProbeHandler {
public:
    ProbeHandler() noexcept = default;
    virtual ~ProbeHandler() = default;
    ProbeHandler(const ProbeHandler&) = delete;
    ProbeHandler& operator=(const ProbeHandler&) = delete;
    ProbeHandler(ProbeHandler&&) = delete;
    ProbeHandler& operator=(ProbeHandler&&) = delete;

    [[nodiscard]] virtual std::string_view id() const noexcept = 0;

    /// Checks the item's probe parameters when the catalog is loaded. @return kOk or kInvalidArgument.
    [[nodiscard]] virtual takt::Status validate(const Item& item) const = 0;

    /// Measures @p item. Bounded by the context's cancel flag and the handler's own deadlines.
    [[nodiscard]] virtual Measurement measure(const Item& item, const EngineContext& context) const = 0;

    /// The lane the scan measures @p item in: items of one lane are measured one after another, lanes side by side
    /// (docs/ARCHITECTURE.md, 5.1). The default is the probe's id, so a slow tool runs once at a time; a probe of files
    /// gives one lane per file system, so disks are read in parallel but each by one reader.
    [[nodiscard]] virtual std::string lane(const Item& item, const EngineContext& context) const;
};

/// Collects the items a provider makes, stamping each with the provider's id and its place in the provider's list,
/// and the problems it meets (an item it had to leave out, a file it could not read).
class ItemSink final {
public:
    ItemSink(std::vector<Item>& items, std::vector<LoadIssue>& issues) noexcept : items_{&items}, issues_{&issues} {}

    /// Starts the items of @p provider: their order counts from 0 again.
    void begin(std::string_view provider);
    /// Adds @p item as the next of the current provider.
    void add(Item item);
    /// Reports a problem of the current provider about @p item_id (empty: about the provider itself).
    void report(std::string item_id, std::string message);

private:
    std::vector<Item>* items_;
    std::vector<LoadIssue>* issues_;
    std::string provider_;
    std::uint32_t next_order_{0U};
};

/// Makes the items of one area: "user-caches", "browsers", "dev-tools", "containers"...
class ItemProvider {
public:
    ItemProvider() noexcept = default;
    virtual ~ItemProvider() = default;
    ItemProvider(const ItemProvider&) = delete;
    ItemProvider& operator=(const ItemProvider&) = delete;
    ItemProvider(ItemProvider&&) = delete;
    ItemProvider& operator=(ItemProvider&&) = delete;

    [[nodiscard]] virtual std::string_view id() const noexcept = 0;

    /// Adds this area's items for @p context to @p sink. Items that do not apply (a program that is not
    /// installed) may be left out, or added and measured as absent.
    virtual void provide(const CatalogContext& context, ItemSink& sink) const = 0;
};

}  // namespace house::core

#endif  // HOUSE_CORE_REGISTRY_HANDLERS_HPP
