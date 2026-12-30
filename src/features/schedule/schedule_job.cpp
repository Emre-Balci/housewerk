#include "features/schedule/schedule_job.hpp"
#include "core/text.hpp"

#include <utility>

namespace house::schedule {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] std::string where_of(const Setup& setup) {
    if (setup.via == Via::kCron) {
        return std::string{tr("a crontab line")};
    }
    return std::string{setup.system ? tr("a systemd system timer") : tr("a systemd user timer")};
}

}  // namespace

ScheduleJob::ScheduleJob(std::function<Setup()> setup_for, std::string program)
    : setup_for_{std::move(setup_for)}, program_{std::move(program)} {}

ScheduleJob::~ScheduleJob() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool ScheduleJob::refresh() {
    return start(Action::kRefresh, ScheduleSpec{});
}

bool ScheduleJob::set(const ScheduleSpec& spec) {
    return start(Action::kSet, spec);
}

bool ScheduleJob::remove() {
    return start(Action::kRemove, ScheduleSpec{});
}

bool ScheduleJob::busy() const {
    const std::scoped_lock lock{mutex_};
    return busy_;
}

JobOutcome ScheduleJob::outcome() const {
    const std::scoped_lock lock{mutex_};
    return outcome_;
}

bool ScheduleJob::start(const Action action, const ScheduleSpec& spec) {
    {
        const std::scoped_lock lock{mutex_};
        if (busy_) {
            return false;
        }
        busy_ = true;
    }
    // The previous action's thread has finished (busy_ was false), so joining it does not wait.
    if (thread_.joinable()) {
        thread_.join();
    }
    thread_ = std::thread{[this, action, spec]() { work(action, spec); }};
    return true;
}

void ScheduleJob::work(const Action action, const ScheduleSpec spec) {
    const Setup setup{setup_for_()};
    JobOutcome result{};
    result.done = true;
    result.where = where_of(setup);
    takt::Status status{takt::Status::kOk};
    if (action == Action::kSet) {
        status = install(setup, spec, program_, result.message);
        if (takt::is_ok(status)) {
            result.message = fill(tr("Scheduled: {0}, by {1}."), {describe(spec), result.where});
        }
    } else if (action == Action::kRemove) {
        status = schedule::remove(setup, result.message);
        if (takt::is_ok(status)) {
            result.message = std::string{tr("No scheduled clean any more.")};
        }
    } else {
        // Only the state is read below.
    }
    result.ok = takt::is_ok(status);
    result.state = read_state(setup);
    const std::scoped_lock lock{mutex_};
    outcome_ = std::move(result);
    busy_ = false;
}

}  // namespace house::schedule
