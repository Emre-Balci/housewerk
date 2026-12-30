/// @file network_job.hpp
/// @brief The network report on a thread of its own, for the window (whose thread never reads a file): each refresh
///        takes a snapshot and reports the rates since the previous one; the window polls the result.

#ifndef HOUSE_FEATURES_NETWORK_NETWORK_JOB_HPP
#define HOUSE_FEATURES_NETWORK_NETWORK_JOB_HPP

#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

#include "features/network/network.hpp"

namespace house::network {

/// What the job knows, as of its last refresh.
struct JobView final {
    std::uint64_t refreshes{0};  ///< how many refreshes ended (0: none yet)
    Report report;
};

/// How a refresh gets its facts: the real system in the window, made-up ones in tests.
struct JobSources final {
    platform::SystemRoots roots;
    SocketReader sockets;  ///< platform::read_inet_sockets when empty
    /// Who is logged in; platform::read_logins(roots) when empty.
    std::function<Expected<std::vector<platform::LoginRecord>>()> logins;
};

class NetworkJob final {
public:
    /// @p uid and @p root: this process's.
    NetworkJob(JobSources sources, std::uint32_t uid, bool root);
    /// Waits for the running refresh to end.
    ~NetworkJob();
    NetworkJob(const NetworkJob&) = delete;
    NetworkJob& operator=(const NetworkJob&) = delete;
    NetworkJob(NetworkJob&&) = delete;
    NetworkJob& operator=(NetworkJob&&) = delete;

    /// Takes a snapshot and reports it, with the rates since the previous refresh. @p all: also closing connections.
    /// @return false while another refresh runs.
    [[nodiscard]] bool refresh(bool all);

    [[nodiscard]] bool busy() const;
    [[nodiscard]] JobView view() const;

private:
    void work(bool all);

    JobSources sources_;
    std::uint32_t uid_{0};
    bool root_{false};
    mutable std::mutex mutex_;
    bool busy_{false};
    JobView view_;
    /// Only the job's thread touches these (one refresh at a time).
    std::unique_ptr<Snapshot> previous_;
    bool accounts_read_{false};
    std::vector<platform::Account> accounts_;
    std::thread thread_;
};

}  // namespace house::network

#endif  // HOUSE_FEATURES_NETWORK_NETWORK_JOB_HPP
