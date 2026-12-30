#include "features/history/history_job.hpp"

#include <utility>

#include "core/clock.hpp"

namespace house::history {

HistoryJob::HistoryJob(std::function<std::string()> file_for) : file_for_{std::move(file_for)} {}

HistoryJob::~HistoryJob() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool HistoryJob::refresh() {
    {
        const std::scoped_lock lock{mutex_};
        if (busy_) {
            return false;
        }
        busy_ = true;
    }
    // The previous read's thread has finished (busy_ was false), so joining it does not wait.
    if (thread_.joinable()) {
        thread_.join();
    }
    thread_ = std::thread{[this]() { work(); }};
    return true;
}

bool HistoryJob::busy() const {
    const std::scoped_lock lock{mutex_};
    return busy_;
}

std::uint64_t HistoryJob::finished() const {
    const std::scoped_lock lock{mutex_};
    return finished_;
}

HistoryLoad HistoryJob::result() const {
    const std::scoped_lock lock{mutex_};
    return result_;
}

void HistoryJob::work() {
    HistoryLoad load{load_history(file_for_(), core::wall_now())};
    const std::scoped_lock lock{mutex_};
    result_ = std::move(load);
    ++finished_;
    busy_ = false;
}

}  // namespace house::history
