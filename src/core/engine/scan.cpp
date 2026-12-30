#include "core/engine/scan.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>

#include "core/text.hpp"
#include "takt/time/clock.hpp"

static_assert(std::atomic<std::size_t>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);

namespace house::core {

namespace {

/// Items measured one after another.
struct Lane final {
    std::vector<std::size_t> items;
};

[[nodiscard]] std::vector<Lane> make_lanes(const std::vector<Item>& items, const Registries& registries,
                                           const EngineContext& context) {
    std::vector<Lane> lanes{};
    std::map<std::string, std::size_t, std::less<>> by_key{};
    for (std::size_t index{0U}; index < items.size(); ++index) {
        const ProbeHandler* const probe{registries.probes.find(items[index].probe.id)};
        // An item without a known probe fails at once, in a lane of its own kind.
        std::string key{(probe == nullptr) ? std::string{} : probe->lane(items[index], context)};
        const auto found{by_key.find(key)};
        if (found == by_key.end()) {
            by_key.emplace(std::move(key), lanes.size());
            lanes.push_back(Lane{{index}});
        } else {
            lanes[found->second].items.push_back(index);
        }
    }
    return lanes;
}

class Scanner final {
public:
    Scanner(const std::vector<Item>& items, const Registries& registries, const EngineContext& context,
            ScanObserver* const observer)
        : items_{&items},
          registries_{&registries},
          context_{context},
          observer_{observer},
          measurements_(items.size()) {
        context_.cancel = &stop_;
        lanes_ = make_lanes(items, registries, context_);
    }

    [[nodiscard]] std::size_t lane_count() const noexcept {
        return lanes_.size();
    }

    /// Runs lanes until none is left. Each lane is taken by one worker.
    void work() {
        for (std::size_t round{0U}; round < lanes_.size(); ++round) {
            const std::size_t lane{next_lane_.fetch_add(1U)};
            if (lane >= lanes_.size()) {
                break;
            }
            for (const std::size_t index : lanes_[lane].items) {
                measure(index);
            }
        }
        const std::scoped_lock lock{mutex_};
        --active_;
        done_.notify_all();
    }

    void started() {
        const std::scoped_lock lock{mutex_};
        ++active_;
    }

    /// Waits up to @p poll for every worker to finish. @return true when they have.
    [[nodiscard]] bool wait(const std::chrono::milliseconds poll) {
        std::unique_lock<std::mutex> lock{mutex_};
        return done_.wait_for(lock, poll, [this]() noexcept { return active_ == 0U; });
    }

    void stop() noexcept {
        stop_.store(true, std::memory_order_relaxed);
    }

    [[nodiscard]] std::vector<Measurement> take() noexcept {
        return std::move(measurements_);
    }

private:
    void measure(const std::size_t index) {
        const Item& item{(*items_)[index]};
        Measurement measurement{};
        const ProbeHandler* const probe{registries_->probes.find(item.probe.id)};
        if (stop_.load(std::memory_order_relaxed)) {
            measurement.state = MeasureState::kCancelled;
        } else if (probe == nullptr) {
            measurement.state = MeasureState::kFailed;
            measurement.status = takt::Status::kNotFound;
            measurement.note = fill(tr("unknown probe \"{0}\""), {item.probe.id});
        } else {
            measurement = probe->measure(item, context_);
            if (measurement.state == MeasureState::kPending) {
                // A probe that returned without deciding was stopped by the cancel.
                measurement.state =
                    stop_.load(std::memory_order_relaxed) ? MeasureState::kCancelled : MeasureState::kFailed;
            }
        }
        // Each index belongs to one lane, so no other thread writes this element.
        measurements_[index] = measurement;
        if (observer_ != nullptr) {
            observer_->measured(index, item, measurement);
        }
    }

    const std::vector<Item>* items_;
    const Registries* registries_;
    EngineContext context_;
    ScanObserver* observer_;
    std::vector<Measurement> measurements_;
    std::vector<Lane> lanes_;
    std::atomic<std::size_t> next_lane_{0U};
    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::condition_variable done_;
    std::size_t active_{0U};
};

}  // namespace

std::vector<Item> build_items(const Registries& registries, const CatalogContext& context, const Guards& guards,
                              std::vector<LoadIssue>& issues) {
    std::vector<Item> provided{provide_items(registries.providers, context, issues)};
    std::vector<Item> items{};
    std::set<std::string, std::less<>> seen{};
    for (Item& item : provided) {
        if (!seen.insert(item.id).second) {
            issues.push_back(LoadIssue{item.provider, item.id,
                                       std::string{tr("another item has the same id: this one is left out")}});
        } else if (guards.excludes_item(item.id)) {
            // The user's exclusion: left out silently.
        } else if (!guards.policy().allows_group(item.group)) {
            // The administrator's policy: left out silently, like an exclusion.
        } else {
            items.push_back(std::move(item));
        }
    }
    return items;
}

ScanResult scan(const std::vector<Item>& items, const Registries& registries, const EngineContext& context,
                const ScanOptions& options, ScanObserver* const observer) {
    Scanner scanner{items, registries, context, observer};
    const std::size_t threads{std::min(std::max(options.threads, std::size_t{1U}), scanner.lane_count())};
    std::vector<std::thread> workers{};
    for (std::size_t index{0U}; index < threads; ++index) {
        scanner.started();
        workers.emplace_back([&scanner]() { scanner.work(); });
    }

    ScanResult result{};
    const takt::TimePoint start{takt::MonotonicClock::now()};
    const std::chrono::milliseconds poll{std::max(options.poll, std::chrono::milliseconds{1})};
    // Rounds enough to reach the time limit, then one more after stopping, for the lanes to see it.
    const std::uint64_t rounds{static_cast<std::uint64_t>(options.time_limit / poll) + 2U};
    bool finished{workers.empty()};
    for (std::uint64_t round{0U}; !finished && (round < rounds); ++round) {
        finished = scanner.wait(poll);
        if (!finished && context.cancelled()) {
            result.cancelled = true;
            scanner.stop();
        }
        if (!finished && ((takt::MonotonicClock::now() - start) >= options.time_limit)) {
            result.timed_out = true;
            scanner.stop();
        }
    }
    if (!finished) {
        // Out of rounds: the lanes stop before their next item; joining waits for the items being measured, which
        // their own deadlines bound.
        result.timed_out = true;
        scanner.stop();
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
    result.measurements = scanner.take();
    return result;
}

}  // namespace house::core
