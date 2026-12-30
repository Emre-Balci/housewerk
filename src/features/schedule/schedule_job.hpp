/// @file schedule_job.hpp
/// @brief The schedule's actions on a thread of their own, for the window (whose thread never runs a program or
///        touches a file): read the state, set, remove. One action at a time; the window polls the outcome.

#ifndef HOUSE_FEATURES_SCHEDULE_SCHEDULE_JOB_HPP
#define HOUSE_FEATURES_SCHEDULE_SCHEDULE_JOB_HPP

#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "features/schedule/schedule.hpp"

namespace house::schedule {

struct JobOutcome final {
    bool done{false};
    bool ok{true};
    ScheduleState state;  ///< after the action
    std::string where;    ///< "a systemd user timer", "a crontab line"
    std::string message;  ///< what went wrong, or what was done
};

class ScheduleJob final {
public:
    /// @p setup_for makes the setup on the worker thread (detect_setup() in the window; a fake in tests);
    /// @p program is the absolute path of `housewerk` that the timer runs.
    ScheduleJob(std::function<Setup()> setup_for, std::string program);
    /// Waits for the running action to end.
    ~ScheduleJob();
    ScheduleJob(const ScheduleJob&) = delete;
    ScheduleJob& operator=(const ScheduleJob&) = delete;
    ScheduleJob(ScheduleJob&&) = delete;
    ScheduleJob& operator=(ScheduleJob&&) = delete;

    /// Starts an action. @return false while another one runs.
    [[nodiscard]] bool refresh();
    [[nodiscard]] bool set(const ScheduleSpec& spec);
    [[nodiscard]] bool remove();

    [[nodiscard]] bool busy() const;
    /// @return the outcome of the last action once it ended (done false before).
    [[nodiscard]] JobOutcome outcome() const;

private:
    enum class Action : std::uint8_t { kRefresh, kSet, kRemove };
    [[nodiscard]] bool start(Action action, const ScheduleSpec& spec);
    void work(Action action, ScheduleSpec spec);

    std::function<Setup()> setup_for_;
    std::string program_;
    mutable std::mutex mutex_;
    bool busy_{false};
    JobOutcome outcome_;
    std::thread thread_;
};

}  // namespace house::schedule

#endif  // HOUSE_FEATURES_SCHEDULE_SCHEDULE_JOB_HPP
