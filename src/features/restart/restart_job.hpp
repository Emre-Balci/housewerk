/// @file restart_job.hpp
/// @brief check-restart on a thread of its own, for the window (whose thread never reads a file): one check at a
///        time, the window polls the outcome.

#ifndef HOUSE_FEATURES_RESTART_RESTART_JOB_HPP
#define HOUSE_FEATURES_RESTART_RESTART_JOB_HPP

#include <cstdint>
#include <mutex>
#include <thread>

#include "features/restart/restart.hpp"

namespace house::restart {

/// What the job knows, as of its last check.
struct JobView final {
    std::uint64_t checks{0};  ///< how many checks ended (0: none yet)
    Report report;
};

class RestartJob final {
public:
    /// @p roots: the real system in the window, a fixture tree in tests. @p root and @p self_pid: this process's.
    RestartJob(platform::SystemRoots roots, bool root, std::int32_t self_pid);
    /// Waits for the running check to end.
    ~RestartJob();
    RestartJob(const RestartJob&) = delete;
    RestartJob& operator=(const RestartJob&) = delete;
    RestartJob(RestartJob&&) = delete;
    RestartJob& operator=(RestartJob&&) = delete;

    /// Starts a check. @return false while one runs.
    [[nodiscard]] bool start();
    [[nodiscard]] bool busy() const;
    [[nodiscard]] JobView view() const;

private:
    void work();

    platform::SystemRoots roots_;
    bool root_{false};
    std::int32_t self_pid_{0};
    mutable std::mutex mutex_;
    bool busy_{false};
    JobView view_;
    std::thread thread_;
};

}  // namespace house::restart

#endif  // HOUSE_FEATURES_RESTART_RESTART_JOB_HPP
