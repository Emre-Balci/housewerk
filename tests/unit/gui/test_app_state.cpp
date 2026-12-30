// The window's state, driven by events as a backend sends them.

#include <string>
#include <vector>

#include "core/model/item_builder.hpp"
#include "gui/app_state.hpp"
#include "test_framework.hpp"

using house::gui::AppState;
using house::gui::Event;
using house::gui::EventKind;

namespace {

[[nodiscard]] Event event_of(const EventKind kind, const house::gui::RequestId request) {
    Event event{};
    event.kind = kind;
    event.request = request;
    return event;
}

[[nodiscard]] house::core::Measurement measured(const std::uint64_t bytes) {
    house::core::Measurement measurement{};
    measurement.state = house::core::MeasureState::kMeasured;
    measurement.bytes = bytes;
    return measurement;
}

}  // namespace

TEST_CASE(state_follows_a_scan_and_its_ticks) {
    AppState state{};
    Event ready{event_of(EventKind::kReady, 0U)};
    ready.info.label = "this computer";
    state.apply(ready);
    CHECK(state.engine == house::gui::EngineState::kReady);

    Event started{event_of(EventKind::kScanStarted, 7U)};
    started.items = {
        house::core::ItemBuilder{"a.ticked", "A", house::core::Group::kSafe}
            .action("delete")
            .checked_by_default(true)
            .take(),
        house::core::ItemBuilder{"b.unticked", "B", house::core::Group::kPersonal}.action("delete").take(),
        house::core::ItemBuilder{"c.reference", "C", house::core::Group::kReference}.checked_by_default(true).take()};
    state.apply(started);
    REQUIRE(state.rows.size() == 3U);
    CHECK(state.scan == 7U);
    CHECK(state.ticked_ids().empty());  // nothing measured yet

    for (std::size_t index{0U}; index < 3U; ++index) {
        Event event{event_of(EventKind::kMeasured, 7U)};
        event.index = index;
        event.measurement = measured(100U * (index + 1U));
        state.apply(event);
    }
    Event stale{event_of(EventKind::kMeasured, 6U)};  // an older scan's event changes nothing
    stale.index = 0U;
    stale.measurement = measured(999U);
    state.apply(stale);
    state.apply(event_of(EventKind::kScanDone, 7U));
    CHECK(state.scan == 0U);
    // The reference item is never cleaned, even ticked.
    CHECK(state.ticked_ids() == (std::vector<std::string>{"a.ticked"}));
    CHECK(state.ticked_bytes() == 400U);
    state.rows[1].ticked = true;
    CHECK(state.ticked_ids() == (std::vector<std::string>{"a.ticked", "b.unticked"}));
}

TEST_CASE(state_follows_a_plan_and_a_clean) {
    AppState state{};
    state.planning = 3U;
    Event ready{event_of(EventKind::kPlanReady, 3U)};
    ready.plan.id = "abc";
    state.apply(ready);
    CHECK(state.has_plan);
    CHECK(state.plan.id == "abc");
    state.begin_clean(4U);
    Event started{event_of(EventKind::kItemStarted, 4U)};
    started.message = "a.ticked";
    state.apply(started);
    CHECK(state.current_item == "a.ticked");
    Event stale_start{event_of(EventKind::kItemStarted, 3U)};  // another request's event changes nothing
    stale_start.message = "other";
    state.apply(stale_start);
    CHECK(state.current_item == "a.ticked");
    Event item{event_of(EventKind::kItemCleaned, 4U)};
    item.result.item_id = "a.ticked";
    state.apply(item);
    Event done{event_of(EventKind::kCleanDone, 4U)};
    done.summary.freed_bytes = 42U;
    state.apply(done);
    CHECK(state.cleaned.size() == 1U);
    CHECK(state.has_summary);
    CHECK(!state.has_plan);
    CHECK(state.summary.freed_bytes == 42U);
    CHECK(state.current_item.empty());

    Event failed{event_of(EventKind::kError, 0U)};
    failed.message = "cannot open";
    state.apply(failed);
    CHECK(state.engine == house::gui::EngineState::kFailed);
    CHECK(state.engine_message == "cannot open");
}

TEST_CASE(state_follows_a_snapshot_before_a_clean) {
    AppState state{};
    state.has_plan = true;
    state.begin_clean(5U);
    state.apply(event_of(EventKind::kSnapshotStarted, 5U));
    CHECK(state.snapshotting);
    Event started{event_of(EventKind::kItemStarted, 5U)};
    started.message = "x";
    state.apply(started);
    CHECK(!state.snapshotting);
    CHECK(state.snapshot_taken);
    state.apply(event_of(EventKind::kCleanDone, 5U));
    CHECK(state.snapshot_taken);  // kept for the summary's notes
    state.begin_clean(6U);
    CHECK(!state.snapshot_taken);

    // A failed snapshot stops the clean and keeps the plan, so the user can look again or go without.
    state.has_plan = true;
    state.apply(event_of(EventKind::kSnapshotStarted, 6U));
    Event failed{event_of(EventKind::kSnapshotFailed, 6U)};
    failed.message = "snapper said no";
    state.apply(failed);
    CHECK(state.cleaning == 0U);
    CHECK(!state.snapshotting);
    CHECK(state.has_plan);
    CHECK(state.last_error == "snapper said no");
}

TEST_CASE(state_drops_the_plan_when_a_plan_or_clean_fails) {
    AppState state{};
    state.has_plan = true;
    state.planning = 8U;
    Event failed{event_of(EventKind::kError, 8U)};
    failed.message = "the plan could not be made";
    state.apply(failed);
    CHECK(state.planning == 0U);
    CHECK(!state.has_plan);

    state.has_plan = true;
    state.begin_clean(9U);
    state.apply(event_of(EventKind::kError, 9U));
    CHECK(state.cleaning == 0U);
    CHECK(!state.has_plan);
}
