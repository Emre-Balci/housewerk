#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "core/engine/scan.hpp"
#include "core/model/item_builder.hpp"
#include "takt/core/status.hpp"
#include "takt/time/clock.hpp"
#include "test_framework.hpp"

using house::core::EngineContext;
using house::core::Group;
using house::core::Item;
using house::core::ItemBuilder;
using house::core::Measurement;
using house::core::MeasureState;
using house::core::Registries;
using house::core::ScanOptions;
using house::core::ScanResult;

namespace {

/// The number written in @p text (digits only; the tests write them).
[[nodiscard]] std::uint64_t number_of(const std::string& text) noexcept {
    std::uint64_t value{0U};
    for (const char digit : text) {
        value = (value * 10U) + static_cast<std::uint64_t>(digit - '0');
    }
    return value;
}

/// What the probe saw, kept by the test (the registry owns the probe).
struct ProbeStats final {
    std::mutex mutex;
    std::vector<std::string> running;
    bool same_lane_overlap{false};
    std::size_t most_at_once{0U};
};

/// Measures an item as the number in its "bytes" parameter, after "ms" milliseconds (cancel checked every ms). Its
/// lane is the "lane" parameter. Counts how many items of one lane run at once.
class SlowProbe final : public house::core::ProbeHandler {
public:
    explicit SlowProbe(ProbeStats& stats) noexcept : stats_{&stats} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return "slow";
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override {
        static_cast<void>(item);
        return takt::Status::kOk;
    }
    [[nodiscard]] std::string lane(const Item& item, const EngineContext& context) const override {
        static_cast<void>(context);
        return *item.probe.parameters.text("lane");
    }
    [[nodiscard]] Measurement measure(const Item& item, const EngineContext& context) const override {
        const std::string lane{*item.probe.parameters.text("lane")};
        enter(lane);
        Measurement measurement{};
        const std::uint64_t milliseconds{number_of(*item.probe.parameters.text("ms"))};
        bool cancelled{false};
        for (std::uint64_t waited{0U}; waited < milliseconds; ++waited) {
            if (context.cancelled()) {
                cancelled = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        if (!cancelled) {
            measurement.state = MeasureState::kMeasured;
            measurement.bytes = number_of(*item.probe.parameters.text("bytes"));
        }
        leave(lane);
        return measurement;
    }

private:
    void enter(const std::string& lane) const {
        const std::scoped_lock lock{stats_->mutex};
        for (const std::string& other : stats_->running) {
            if (other == lane) {
                stats_->same_lane_overlap = true;
            }
        }
        stats_->running.push_back(lane);
        stats_->most_at_once = std::max(stats_->most_at_once, stats_->running.size());
    }
    void leave(const std::string& lane) const {
        const std::scoped_lock lock{stats_->mutex};
        for (auto it{stats_->running.begin()}; it != stats_->running.end(); ++it) {
            if (*it == lane) {
                stats_->running.erase(it);
                break;
            }
        }
    }

    ProbeStats* stats_;
};

class Recorder final : public house::core::ScanObserver {
public:
    void measured(const std::size_t index, const Item& item, const Measurement& measurement) override {
        static_cast<void>(item);
        const std::scoped_lock lock{mutex_};
        indexes.push_back(index);
        states.push_back(measurement.state);
    }
    std::vector<std::size_t> indexes;
    std::vector<MeasureState> states;

private:
    std::mutex mutex_;
};

[[nodiscard]] Item slow_item(const std::string& id, const std::string& lane, const int milliseconds,
                             const std::uint64_t bytes) {
    return ItemBuilder{id, id, Group::kSafe}
        .action("delete")
        .probe("slow")
        .probe_parameter("lane", lane)
        .probe_parameter("ms", std::to_string(milliseconds))
        .probe_parameter("bytes", std::to_string(bytes))
        .take();
}

struct Rig final {
    ProbeStats stats{};
    Registries registries{};
    Rig() {
        CHECK(registries.probes.add(std::make_unique<SlowProbe>(stats)) == takt::Status::kOk);
    }
};

}  // namespace

TEST_CASE(scan_measures_every_item_lanes_in_parallel_one_reader_each) {
    const Rig rig{};
    const std::vector<Item> items{slow_item("a.one", "disk-a", 20, 1U), slow_item("a.two", "disk-a", 20, 2U),
                                  slow_item("b.one", "disk-b", 20, 3U), slow_item("b.two", "disk-b", 20, 4U),
                                  slow_item("c.one", "tool", 20, 5U)};
    Recorder recorder{};
    ScanOptions options{};
    options.threads = 3U;
    const ScanResult result{house::core::scan(items, rig.registries, EngineContext{}, options, &recorder)};
    CHECK(!result.cancelled);
    CHECK(!result.timed_out);
    REQUIRE(result.measurements.size() == 5U);
    for (std::size_t index{0U}; index < items.size(); ++index) {
        CHECK(result.measurements[index].state == MeasureState::kMeasured);
        CHECK(result.measurements[index].bytes == index + 1U);
    }
    CHECK(recorder.indexes.size() == 5U);
    CHECK(!rig.stats.same_lane_overlap);
    CHECK(rig.stats.most_at_once >= 2U);
    CHECK(rig.stats.most_at_once <= 3U);
}

TEST_CASE(scan_reports_an_unknown_probe_as_failed) {
    const Rig rig{};
    std::vector<Item> items{slow_item("a.one", "x", 1, 7U)};
    items.push_back(ItemBuilder{"b.two", "B", Group::kSafe}.action("delete").probe("missing").take());
    const ScanResult result{house::core::scan(items, rig.registries, EngineContext{}, ScanOptions{}, nullptr)};
    REQUIRE(result.measurements.size() == 2U);
    CHECK(result.measurements[0].state == MeasureState::kMeasured);
    CHECK(result.measurements[1].state == MeasureState::kFailed);
    CHECK(result.measurements[1].note.find("missing") != std::string::npos);
}

TEST_CASE(scan_stops_on_cancel_and_marks_the_rest_cancelled) {
    const Rig rig{};
    std::vector<Item> items{};
    for (int index{0}; index < 20; ++index) {
        items.push_back(slow_item("a.item" + std::to_string(index), "one-lane", 50, 1U));
    }
    std::atomic<bool> cancel{false};
    EngineContext context{};
    context.cancel = &cancel;
    // The first item takes 50 ms and the twenty 1 s: a cancel at 200 ms leaves the first measured and the last not,
    // with room for a loaded machine (80 ms was too tight under the full build matrix).
    std::thread canceller{[&cancel]() {
        std::this_thread::sleep_for(std::chrono::milliseconds{200});
        cancel.store(true);
    }};
    ScanOptions options{};
    options.poll = std::chrono::milliseconds{5};
    const ScanResult result{house::core::scan(items, rig.registries, context, options, nullptr)};
    canceller.join();
    CHECK(result.cancelled);
    CHECK(result.measurements.front().state == MeasureState::kMeasured);
    CHECK(result.measurements.back().state == MeasureState::kCancelled);
}

TEST_CASE(scan_stops_at_its_time_limit) {
    const Rig rig{};
    std::vector<Item> items{};
    for (int index{0}; index < 20; ++index) {
        items.push_back(slow_item("a.item" + std::to_string(index), "one-lane", 30, 1U));
    }
    ScanOptions options{};
    options.time_limit = std::chrono::milliseconds{60};
    options.poll = std::chrono::milliseconds{5};
    const takt::TimePoint start{takt::MonotonicClock::now()};
    const ScanResult result{house::core::scan(items, rig.registries, EngineContext{}, options, nullptr)};
    CHECK(result.timed_out);
    CHECK(!result.cancelled);
    CHECK(result.measurements.back().state == MeasureState::kCancelled);
    CHECK((takt::MonotonicClock::now() - start) < std::chrono::seconds{2});
}

TEST_CASE(scan_of_nothing_returns_at_once) {
    const Rig rig{};
    const ScanResult result{
        house::core::scan(std::vector<Item>{}, rig.registries, EngineContext{}, ScanOptions{}, nullptr)};
    CHECK(result.measurements.empty());
    CHECK(!result.timed_out);
}

namespace {

class ListProvider final : public house::core::ItemProvider {
public:
    ListProvider(std::string id, std::vector<Item> items) : id_{std::move(id)}, items_{std::move(items)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return id_;
    }
    void provide(const house::core::CatalogContext& context, house::core::ItemSink& sink) const override {
        static_cast<void>(context);
        for (const Item& item : items_) {
            sink.add(item);
        }
    }

private:
    std::string id_;
    std::vector<Item> items_;
};

}  // namespace

TEST_CASE(build_items_drops_duplicates_exclusions_and_disallowed_groups) {
    Registries registries{};
    CHECK(registries.providers.add(std::make_unique<ListProvider>(
              "first", std::vector<Item>{slow_item("a.keep", "x", 1, 1U), slow_item("a.excluded", "x", 1, 1U)})) ==
          takt::Status::kOk);
    std::vector<Item> second{slow_item("a.keep", "x", 1, 1U)};
    second.push_back(ItemBuilder{"system.logs", "Logs", Group::kSystem}.action("delete").probe("slow").take());
    second.push_back(
        ItemBuilder{"user.downloads", "Downloads", Group::kPersonal}.action("delete").probe("slow").take());
    CHECK(registries.providers.add(std::make_unique<ListProvider>("second", std::move(second))) == takt::Status::kOk);

    house::core::GuardInputs inputs{};
    CHECK(inputs.exclusions.add_item("a.excluded"));
    inputs.policy.allowed_groups = {Group::kSafe, Group::kSystem};
    const house::core::Guards guards{std::move(inputs)};

    std::vector<house::core::LoadIssue> issues{};
    const std::vector<Item> items{house::core::build_items(registries, house::core::CatalogContext{}, guards, issues)};
    REQUIRE(items.size() == 2U);
    CHECK(items[0].id == "a.keep");
    CHECK(items[0].provider == "first");
    CHECK(items[1].id == "system.logs");
    REQUIRE(issues.size() == 1U);
    CHECK(issues[0].item_id == "a.keep");
    CHECK(issues[0].source == "second");
}
