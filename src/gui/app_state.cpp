#include "gui/app_state.hpp"

#include <utility>

namespace house::gui {

void AppState::apply(const Event& event) {
    switch (event.kind) {
        case EventKind::kReady:
            engine = EngineState::kReady;
            info = event.info;
            break;
        case EventKind::kScanStarted:
            scan = event.request;
            rows.clear();
            rows.reserve(event.items.size());
            for (const core::Item& item : event.items) {
                rows.push_back(Row{item, core::Measurement{}, item.checked_by_default});
            }
            break;
        case EventKind::kMeasured:
            if ((event.request == scan) && (event.index < rows.size())) {
                rows[event.index].measurement = event.measurement;
            }
            break;
        case EventKind::kScanDone:
            if (event.request == scan) {
                scan = 0U;
            }
            break;
        case EventKind::kPlanReady:
            if (event.request == planning) {
                planning = 0U;
                plan = event.plan;
                has_plan = true;
            }
            break;
        case EventKind::kSnapshotStarted:
            if (event.request == cleaning) {
                snapshotting = true;
            }
            break;
        case EventKind::kSnapshotFailed:
            // The engine keeps the plan: the plan window stays, with the reason.
            if (event.request == cleaning) {
                cleaning = 0U;
                snapshotting = false;
                last_error = event.message;
            }
            break;
        case EventKind::kItemStarted:
            if (event.request == cleaning) {
                if (snapshotting) {
                    snapshot_taken = true;
                }
                snapshotting = false;
                current_item = event.message;
            }
            break;
        case EventKind::kItemCleaned:
            if (event.request == cleaning) {
                cleaned.push_back(event.result);
            }
            break;
        case EventKind::kCleanDone:
            if (event.request == cleaning) {
                cleaning = 0U;
                snapshot_taken = snapshot_taken || snapshotting;
                snapshotting = false;
                current_item.clear();
                summary = event.summary;
                has_summary = true;
                has_plan = false;
            }
            break;
        case EventKind::kError:
            apply_error(event);
            break;
    }
}

void AppState::apply_error(const Event& event) {
    if (event.request == 0U) {
        engine = EngineState::kFailed;
        engine_message = event.message;
        return;
    }
    last_error = event.message;
    if (event.request == scan) {
        scan = 0U;
    }
    if (event.request == planning) {
        // A failed plan leaves none: a shown plan was for other options than the ones now asked for.
        planning = 0U;
        has_plan = false;
    }
    if (event.request == cleaning) {
        // The plan was used up (or never reached the engine): plan again.
        cleaning = 0U;
        snapshotting = false;
        current_item.clear();
        has_plan = false;
    }
}

void AppState::begin_clean(const RequestId request) {
    cleaning = request;
    cleaned.clear();
    current_item.clear();
    snapshotting = false;
    snapshot_taken = false;
    last_error.clear();
}

std::vector<std::string> AppState::ticked_ids() const {
    std::vector<std::string> ids{};
    for (const Row& row : rows) {
        if (row.ticked && core::group_is_cleanable(row.item.group) && row.measurement.has_content()) {
            ids.push_back(row.item.id);
        }
    }
    return ids;
}

std::uint64_t AppState::ticked_bytes() const noexcept {
    std::uint64_t total{0U};
    for (const Row& row : rows) {
        if (row.ticked && row.item.count_in_total && row.measurement.has_content()) {
            total += row.measurement.bytes;
        }
    }
    return total;
}

}  // namespace house::gui
