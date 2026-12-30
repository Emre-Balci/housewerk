/// @file memory_job.hpp
/// @brief The memory status and a free-up on a thread of their own, for the window (whose thread never reads a file):
///        one action at a time, the window polls the outcome.

#ifndef HOUSE_FEATURES_MEMORY_MEMORY_JOB_HPP
#define HOUSE_FEATURES_MEMORY_MEMORY_JOB_HPP

#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "features/memory/memory.hpp"

namespace house::memory {

/// What the job knows, as of its last action.
struct JobView final {
    std::uint64_t refreshes{0};  ///< how many status reads ended (0: none yet)
    MemoryStatus status;
    FreeContext context;
    std::uint64_t frees{0};  ///< how many free-ups ended
    FreeResult freed;        ///< the last free-up's result
};

class MemoryJob final {
public:
    /// @p roots: the real system in the window, a fixture tree in tests. @p uid and @p root: this process's.
    MemoryJob(platform::SystemRoots roots, std::uint32_t uid, bool root, FreeHooks hooks);
    /// Waits for the running action to end.
    ~MemoryJob();
    MemoryJob(const MemoryJob&) = delete;
    MemoryJob& operator=(const MemoryJob&) = delete;
    MemoryJob(MemoryJob&&) = delete;
    MemoryJob& operator=(MemoryJob&&) = delete;

    /// Reads the status (with the @p top biggest processes) and what this process may free. @return false while
    /// another action runs.
    [[nodiscard]] bool refresh(std::size_t top);
    /// Runs @p actions, then reads the status again. @return false while another action runs.
    [[nodiscard]] bool free(std::vector<FreeAction> actions, std::size_t top);

    [[nodiscard]] bool busy() const;
    [[nodiscard]] JobView view() const;

private:
    [[nodiscard]] bool start(std::vector<FreeAction> actions, bool free_up, std::size_t top);
    void work(const std::vector<FreeAction>& actions, bool free_up, std::size_t top);

    platform::SystemRoots roots_;
    std::uint32_t uid_{0};
    bool root_{false};
    FreeHooks hooks_;
    mutable std::mutex mutex_;
    bool busy_{false};
    JobView view_;
    std::thread thread_;
};

}  // namespace house::memory

#endif  // HOUSE_FEATURES_MEMORY_MEMORY_JOB_HPP
