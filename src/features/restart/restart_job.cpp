#include "features/restart/restart_job.hpp"

#include <utility>

namespace house::restart {

RestartJob::RestartJob(platform::SystemRoots roots, const bool root, const std::int32_t self_pid)
    : roots_{std::move(roots)}, root_{root}, self_pid_{self_pid} {}

RestartJob::~RestartJob() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool RestartJob::start() {
    {
        const std::scoped_lock lock{mutex_};
        if (busy_) {
            return false;
        }
        busy_ = true;
    }
    // The previous check's thread has finished (busy_ was false), so joining it does not wait.
    if (thread_.joinable()) {
        thread_.join();
    }
    thread_ = std::thread{[this]() { work(); }};
    return true;
}

bool RestartJob::busy() const {
    const std::scoped_lock lock{mutex_};
    return busy_;
}

JobView RestartJob::view() const {
    const std::scoped_lock lock{mutex_};
    return view_;
}

void RestartJob::work() {
    Report report{check(roots_, root_, self_pid_)};
    const std::scoped_lock lock{mutex_};
    view_.report = std::move(report);
    ++view_.checks;
    busy_ = false;
}

}  // namespace house::restart
