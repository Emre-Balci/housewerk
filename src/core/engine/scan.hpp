/// @file scan.hpp
/// @brief The scan (docs/ARCHITECTURE.md, 5.1): the items of a run, and their measurement in lanes.
///
/// build_items() turns the registered providers into the items of a run: duplicates, excluded items and groups the
/// system policy does not allow are left out. scan() then measures each item through its probe. Items are grouped in
/// lanes (ProbeHandler::lane()): one lane's items are measured one after another, and up to ScanOptions::threads
/// lanes side by side. The observer hears of each item as soon as it is measured, from the thread that measured it.
/// A cancel or the time limit stops the scan before the next item; items not measured are reported cancelled.

#ifndef HOUSE_CORE_ENGINE_SCAN_HPP
#define HOUSE_CORE_ENGINE_SCAN_HPP

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/catalog/item_json.hpp"
#include "core/guards/guards.hpp"
#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "core/model/measurement.hpp"
#include "core/registry/registry.hpp"

namespace house::core {

/// Makes the items of a run: every provider's items for @p context, without a second item of an id already seen,
/// items the user's exclusions hide, and items of groups the system policy does not allow. What was left out and
/// why goes to @p issues (exclusions are the user's choice and are not reported).
[[nodiscard]] std::vector<Item> build_items(const Registries& registries, const CatalogContext& context,
                                            const Guards& guards, std::vector<LoadIssue>& issues);

/// Hears what the scan finds. Called from the scan's worker threads, one call at a time per lane but several lanes
/// at once: an implementation must be thread-safe (a GUI queues the events and polls them each frame).
class ScanObserver {
public:
    ScanObserver() noexcept = default;
    virtual ~ScanObserver() = default;
    ScanObserver(const ScanObserver&) = delete;
    ScanObserver& operator=(const ScanObserver&) = delete;
    ScanObserver(ScanObserver&&) = delete;
    ScanObserver& operator=(ScanObserver&&) = delete;

    /// The item @p index of the scanned list is measured (or cancelled, or failed).
    virtual void measured(std::size_t index, const Item& item, const Measurement& measurement) = 0;
};

struct ScanOptions final {
    /// Lanes measured at the same time; at least 1.
    std::size_t threads{4U};
    /// The whole scan stops after this; the items not measured by then are cancelled.
    std::chrono::milliseconds time_limit{std::chrono::minutes{30}};
    /// How often the waiting thread looks at the cancel flag and the time limit.
    std::chrono::milliseconds poll{std::chrono::milliseconds{50}};
};

struct ScanResult final {
    /// One per item, in the order of the scanned list.
    std::vector<Measurement> measurements;
    bool cancelled{false};
    bool timed_out{false};
};

/// Measures @p items. @p context gives the user's cancel flag (it may be null); the handlers get a context whose
/// flag also turns true at the time limit. Blocks until every lane has stopped. @p observer may be null.
[[nodiscard]] ScanResult scan(const std::vector<Item>& items, const Registries& registries,
                              const EngineContext& context, const ScanOptions& options, ScanObserver* observer);

}  // namespace house::core

#endif  // HOUSE_CORE_ENGINE_SCAN_HPP
