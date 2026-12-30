/// @file processes_watch_job.hpp
/// @brief The live processes view on a thread of its own, for the window (whose thread never reads a file): each
///        refresh takes a snapshot and reports the interval since the previous one; the window polls the result.

#ifndef HOUSE_FEATURES_PROCESSES_PROCESSES_WATCH_JOB_HPP
#define HOUSE_FEATURES_PROCESSES_PROCESSES_WATCH_JOB_HPP

#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

#include "features/processes/processes_watch.hpp"

namespace house::processes {

/// What the job knows, as of its last refresh.
struct WatchView final {
    std::uint64_t refreshes{0};  ///< refreshes that produced a sample (the first only takes a snapshot)
    WatchSample sample;
    WatchHistory history;
};

class ProcessesWatchJob final {
public:
    /// @p roots: the real system in the window, a fixture tree in tests.
    explicit ProcessesWatchJob(platform::SystemRoots roots);
    /// Waits for the running refresh to end.
    ~ProcessesWatchJob();
    ProcessesWatchJob(const ProcessesWatchJob&) = delete;
    ProcessesWatchJob& operator=(const ProcessesWatchJob&) = delete;
    ProcessesWatchJob(ProcessesWatchJob&&) = delete;
    ProcessesWatchJob& operator=(ProcessesWatchJob&&) = delete;

    /// Takes a snapshot and, from the second refresh on, reports the interval since the previous one, its @p top
    /// busiest processes by @p sort. @return false while another refresh runs.
    [[nodiscard]] bool refresh(WatchSort sort, std::size_t top);

    [[nodiscard]] bool busy() const;
    [[nodiscard]] WatchView view() const;

private:
    void work(WatchSort sort, std::size_t top);

    platform::SystemRoots roots_;
    mutable std::mutex mutex_;
    bool busy_{false};
    WatchView view_;
    /// Only the job's thread touches these (one refresh at a time).
    std::unique_ptr<Snapshot> previous_;
    bool accounts_read_{false};
    std::vector<platform::Account> accounts_;
    std::thread thread_;
};

}  // namespace house::processes

#endif  // HOUSE_FEATURES_PROCESSES_PROCESSES_WATCH_JOB_HPP
