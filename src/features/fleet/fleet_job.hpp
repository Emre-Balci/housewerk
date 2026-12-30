/// @file fleet_job.hpp
/// @brief `fleet` on a thread of its own, for the window (whose thread never reads a file or waits on ssh): it loads
///        the recent servers, reads a hosts file and asks the servers, one task at a time; the window polls the view.

#ifndef HOUSE_FEATURES_FLEET_FLEET_JOB_HPP
#define HOUSE_FEATURES_FLEET_FLEET_JOB_HPP

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "features/fleet/fleet.hpp"

namespace house::fleet {

/// What the person asked: the servers typed (commas or spaces), a hosts file (absolute; empty for none), sudo, and
/// how many at a time.
struct FleetRequest final {
    std::string servers;
    std::string hosts_file;
    bool sudo{false};
    std::size_t parallel{kDefaultParallel};
};

/// What the job knows.
struct FleetView final {
    std::uint64_t runs{0U};             ///< runs ended (0: none yet)
    bool cancelled{false};              ///< the last run was stopped
    std::vector<HostResult> results;    ///< of the last run that asked
    std::vector<std::string> problems;  ///< why the last request asked nothing (a bad server, an unreadable file)
    bool recent_loaded{false};
    std::vector<std::string> recent;  ///< the recent servers' destinations, newest first
};

class FleetJob final {
public:
    /// @p load_recent runs on the job's thread and returns the recent servers' destinations. @p ssh_program: empty
    /// for core::kSshProgram (tests give a stand-in).
    explicit FleetJob(std::function<std::vector<std::string>()> load_recent, std::string ssh_program = {});
    /// Stops a running request (ssh is ended) and waits for it.
    ~FleetJob();
    FleetJob(const FleetJob&) = delete;
    FleetJob& operator=(const FleetJob&) = delete;
    FleetJob(FleetJob&&) = delete;
    FleetJob& operator=(FleetJob&&) = delete;

    /// Loads the recent servers. @return false while a task runs.
    [[nodiscard]] bool load_recent();
    /// Asks the servers of @p request. @return false while a task runs.
    [[nodiscard]] bool start(FleetRequest request);
    /// Stops the running request: the servers not yet answered are ended and reported as cancelled.
    void stop() noexcept;
    [[nodiscard]] bool busy() const;
    [[nodiscard]] FleetView view() const;

private:
    [[nodiscard]] bool begin(std::function<void()> task);
    void ask(const FleetRequest& request);

    std::function<std::vector<std::string>()> load_recent_;
    std::string ssh_program_;
    std::atomic<bool> cancel_{false};
    mutable std::mutex mutex_;
    bool busy_{false};
    FleetView view_;
    std::thread thread_;
};

}  // namespace house::fleet

#endif  // HOUSE_FEATURES_FLEET_FLEET_JOB_HPP
