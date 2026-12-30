// The names of the model's enumerations, as used in JSON, the history and the command line.

#include <array>
#include <string_view>

#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"

namespace house::core {

std::string_view measure_state_name(const MeasureState state) noexcept {
    std::string_view name{"pending"};
    switch (state) {
        case MeasureState::kPending:
            name = "pending";
            break;
        case MeasureState::kMeasured:
            name = "measured";
            break;
        case MeasureState::kPartial:
            name = "partial";
            break;
        case MeasureState::kAbsent:
            name = "absent";
            break;
        case MeasureState::kUnavailable:
            name = "unavailable";
            break;
        case MeasureState::kFailed:
            name = "failed";
            break;
        case MeasureState::kCancelled:
            name = "cancelled";
            break;
    }
    return name;
}

std::string_view root_action_name(const RootAction action) noexcept {
    std::string_view name{"delete"};
    switch (action) {
        case RootAction::kDelete:
            name = "delete";
            break;
        case RootAction::kDeleteContents:
            name = "delete-contents";
            break;
        case RootAction::kTruncate:
            name = "truncate";
            break;
        case RootAction::kTrash:
            name = "trash";
            break;
    }
    return name;
}

takt::Status parse_root_action(const std::string_view name, RootAction& action) noexcept {
    takt::Status status{takt::Status::kInvalidArgument};
    constexpr std::array<RootAction, 4U> kActions{RootAction::kDelete, RootAction::kDeleteContents,
                                                  RootAction::kTruncate, RootAction::kTrash};
    for (const RootAction candidate : kActions) {
        if (root_action_name(candidate) == name) {
            action = candidate;
            status = takt::Status::kOk;
            break;
        }
    }
    return status;
}

std::string_view skip_reason_name(const SkipReason reason) noexcept {
    std::string_view name{"protected"};
    switch (reason) {
        case SkipReason::kProtected:
            name = "protected";
            break;
        case SkipReason::kTooBroad:
            name = "too-broad";
            break;
        case SkipReason::kForeignFs:
            name = "foreign-file-system";
            break;
        case SkipReason::kExcluded:
            name = "excluded";
            break;
        case SkipReason::kPolicy:
            name = "policy";
            break;
        case SkipReason::kGone:
            name = "gone";
            break;
        case SkipReason::kTooNew:
            name = "too-new";
            break;
        case SkipReason::kKeptNewest:
            name = "kept-newest";
            break;
        case SkipReason::kInUse:
            name = "in-use";
            break;
        case SkipReason::kNeedsRoot:
            name = "needs-root";
            break;
        case SkipReason::kNotPermitted:
            name = "not-permitted";
            break;
        case SkipReason::kUnsafePath:
            name = "unsafe-path";
            break;
        case SkipReason::kError:
            name = "error";
            break;
    }
    return name;
}

std::string_view outcome_name(const Outcome outcome) noexcept {
    std::string_view name{"cleaned"};
    switch (outcome) {
        case Outcome::kCleaned:
            name = "cleaned";
            break;
        case Outcome::kPartial:
            name = "partial";
            break;
        case Outcome::kNothingToDo:
            name = "nothing-to-do";
            break;
        case Outcome::kSkipped:
            name = "skipped";
            break;
        case Outcome::kFailed:
            name = "failed";
            break;
        case Outcome::kCancelled:
            name = "cancelled";
            break;
        case Outcome::kDryRun:
            name = "dry-run";
            break;
    }
    return name;
}

bool parse_outcome(const std::string_view name, Outcome& outcome) noexcept {
    constexpr std::array<Outcome, 7U> kAll{Outcome::kCleaned, Outcome::kPartial, Outcome::kNothingToDo,
                                           Outcome::kSkipped, Outcome::kFailed,  Outcome::kCancelled,
                                           Outcome::kDryRun};
    bool found{false};
    for (const Outcome candidate : kAll) {
        if (!found && (outcome_name(candidate) == name)) {
            outcome = candidate;
            found = true;
        }
    }
    return found;
}

bool parse_measure_state(const std::string_view name, MeasureState& state) noexcept {
    constexpr std::array<MeasureState, 7U> kAll{
        MeasureState::kPending,     MeasureState::kMeasured, MeasureState::kPartial,  MeasureState::kAbsent,
        MeasureState::kUnavailable, MeasureState::kFailed,   MeasureState::kCancelled};
    bool found{false};
    for (const MeasureState candidate : kAll) {
        if (!found && (measure_state_name(candidate) == name)) {
            state = candidate;
            found = true;
        }
    }
    return found;
}

bool parse_skip_reason(const std::string_view name, SkipReason& reason) noexcept {
    constexpr std::array<SkipReason, 13U> kAll{
        SkipReason::kProtected, SkipReason::kTooBroad,  SkipReason::kForeignFs,    SkipReason::kExcluded,
        SkipReason::kPolicy,    SkipReason::kGone,      SkipReason::kTooNew,       SkipReason::kKeptNewest,
        SkipReason::kInUse,     SkipReason::kNeedsRoot, SkipReason::kNotPermitted, SkipReason::kUnsafePath,
        SkipReason::kError};
    bool found{false};
    for (const SkipReason candidate : kAll) {
        if (!found && (skip_reason_name(candidate) == name)) {
            reason = candidate;
            found = true;
        }
    }
    return found;
}

bool outcome_needs_attention(const Outcome outcome) noexcept {
    return (outcome == Outcome::kPartial) || (outcome == Outcome::kSkipped) || (outcome == Outcome::kFailed);
}

}  // namespace house::core
