/// @file processes_job.hpp
/// @brief The process check and "End process" on a thread of their own, for the window (whose thread never reads a
///        file or waits): one action at a time, the window polls the outcome.

#ifndef HOUSE_FEATURES_PROCESSES_PROCESSES_JOB_HPP
#define HOUSE_FEATURES_PROCESSES_PROCESSES_JOB_HPP

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "features/processes/end_process.hpp"
#include "features/processes/processes_format.hpp"
#include "features/processes/rules.hpp"
#include "takt/time/clock.hpp"

namespace house::processes {

enum class JobKind : std::uint8_t { kNone, kChecking, kEnding, kAsking };

/// What the job knows, as of its last action.
struct JobView final {
    JobKind running{JobKind::kNone};
    std::uint32_t seconds{0U};      ///< the running check's length
    double elapsed{0.0};            ///< seconds since the running action started
    std::uint64_t checks{0U};       ///< how many checks ended
    bool cancelled{false};          ///< the last check was cancelled (its findings are of a short sample)
    std::vector<Finding> findings;  ///< the last check's
    CheckSummary summary;
    /// Start time (ticks) of each finding's main process, to end it only if it is still that process.
    std::vector<std::uint64_t> start_ticks;
    std::uint64_t ends{0U};  ///< how many End process or Send a signal actions ended
    EndResult ended;         ///< the last one's result
    std::uint64_t asks{0U};  ///< how many "may it be ended?" questions were answered
    std::int32_t asked_pid{0};
    bool asked_gone{false};  ///< the process was gone when asked
    std::string refusal;     ///< why asked_pid must not be ended; empty when it may be
};

class ProcessesJob final {
public:
    /// @p roots: the real system in the window, a fixture tree in tests. @p context: this process's identity.
    ProcessesJob(platform::SystemRoots roots, EndContext context);
    /// Cancels and waits for the running action to end.
    ~ProcessesJob();
    ProcessesJob(const ProcessesJob&) = delete;
    ProcessesJob& operator=(const ProcessesJob&) = delete;
    ProcessesJob(ProcessesJob&&) = delete;
    ProcessesJob& operator=(ProcessesJob&&) = delete;

    /// Samples for @p seconds and checks. @return false while another action runs.
    [[nodiscard]] bool check(std::uint32_t seconds);
    /// Ends the sampling early; the findings are those of the shorter sample.
    void cancel() noexcept;
    /// Finds out whether @p pid may be ended (refusal()), for the confirmation. @return false while another action
    /// runs.
    [[nodiscard]] bool ask(std::int32_t pid);
    /// Ends @p pid (see end_process). @return false while another action runs.
    [[nodiscard]] bool end(std::int32_t pid, std::uint64_t start_ticks, std::chrono::milliseconds grace);
    /// Sends @p signal to @p pid (see send_signal); its result is reported as End process's.
    /// @return false while another action runs.
    [[nodiscard]] bool send(std::int32_t pid, std::uint64_t start_ticks, Signal signal,
                            std::chrono::milliseconds grace);

    [[nodiscard]] bool busy() const;
    [[nodiscard]] JobView view() const;

private:
    [[nodiscard]] bool begin(JobKind kind, std::uint32_t seconds);
    void work_check(std::uint32_t seconds);
    void work_ask(std::int32_t pid);
    void work_end(std::int32_t pid, std::uint64_t start_ticks, std::chrono::milliseconds grace);
    void work_send(std::int32_t pid, std::uint64_t start_ticks, Signal signal, std::chrono::milliseconds grace);

    platform::SystemRoots roots_;
    EndContext context_;
    std::atomic<bool> cancel_{false};
    mutable std::mutex mutex_;
    JobKind running_{JobKind::kNone};
    takt::TimePoint started_{};
    std::uint32_t seconds_{0U};
    JobView view_;
    std::thread thread_;
};

}  // namespace house::processes

#endif  // HOUSE_FEATURES_PROCESSES_PROCESSES_JOB_HPP
