/// @file in_process_backend.hpp
/// @brief The engine on a worker thread of this process. The session is opened on that thread (it reads files),
///        requests run one at a time in order, and events gather under a lock until the window polls them.

#ifndef HOUSE_GUI_IN_PROCESS_BACKEND_HPP
#define HOUSE_GUI_IN_PROCESS_BACKEND_HPP

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/engine/session.hpp"
#include "core/engine/snapshot.hpp"
#include "gui/backend.hpp"

namespace house::gui {

class InProcessBackend final : public Backend {
public:
    /// Opens the engine: returns the session, or null with a sentence in its argument. Called on the worker thread.
    using Opener = std::function<std::unique_ptr<core::Session>(std::string& error)>;

    /// Starts the worker, which opens the engine with @p opener and then reports kReady (or kError). @p program is
    /// Housewerk's own executable, for the per-user worker when running as root (empty: none).
    InProcessBackend(Opener opener, std::string program);
    /// Cancels what runs, and waits for the worker to finish its current step.
    ~InProcessBackend() override;
    InProcessBackend(const InProcessBackend&) = delete;
    InProcessBackend& operator=(const InProcessBackend&) = delete;
    InProcessBackend(InProcessBackend&&) = delete;
    InProcessBackend& operator=(InProcessBackend&&) = delete;

    [[nodiscard]] RequestId scan(ScanRequest request) override;
    [[nodiscard]] RequestId plan(PlanRequest request) override;
    [[nodiscard]] RequestId clean(std::string plan_id, bool snapshot) override;
    void cancel(RequestId id) override;
    [[nodiscard]] std::vector<Event> poll() override;

private:
    struct Job final {
        RequestId id{0U};
        std::function<void(RequestId)> run;
    };

    RequestId enqueue(std::function<void(RequestId)> run);
    void work();
    void emit(Event event);
    void run_scan(RequestId id, const ScanRequest& request);
    void run_plan(RequestId id, const PlanRequest& request);
    void run_clean(RequestId id, const std::string& plan_id, bool snapshot);

    Opener opener_;
    std::string program_;
    std::unique_ptr<core::Session> session_;   ///< used by the worker only
    core::SnapshotSetup snapshot_;             ///< the snapshot tool found when the engine opened (worker only)
    std::map<std::string, core::Plan> plans_;  ///< plans the engine made, by id (worker only)

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    std::vector<Event> events_;
    bool stopping_{false};
    RequestId next_id_{1U};
    RequestId running_{0U};
    std::atomic<bool> cancel_{false};
    std::thread worker_;
};

}  // namespace house::gui

#endif  // HOUSE_GUI_IN_PROCESS_BACKEND_HPP
