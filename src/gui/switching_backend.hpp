/// @file switching_backend.hpp
/// @brief The backend the panels hold: it forwards to the engine in use, which the window may replace (this process,
///        or root through pkexec). A replaced engine is shut down on a thread of its own, because ending a process
///        or a scan can take seconds and the window's thread never waits.

#ifndef HOUSE_GUI_SWITCHING_BACKEND_HPP
#define HOUSE_GUI_SWITCHING_BACKEND_HPP

#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "gui/backend.hpp"

namespace house::gui {

class SwitchingBackend final : public Backend {
public:
    explicit SwitchingBackend(std::unique_ptr<Backend> first);
    /// Waits for the replaced engines to finish shutting down.
    ~SwitchingBackend() override;
    SwitchingBackend(const SwitchingBackend&) = delete;
    SwitchingBackend& operator=(const SwitchingBackend&) = delete;
    SwitchingBackend(SwitchingBackend&&) = delete;
    SwitchingBackend& operator=(SwitchingBackend&&) = delete;

    /// Uses @p next from now on. The events of the engine it replaces are dropped, and so are its requests: the
    /// caller starts again (a fresh AppState, a new scan).
    void replace(std::unique_ptr<Backend> next);

    [[nodiscard]] RequestId scan(ScanRequest request) override;
    [[nodiscard]] RequestId plan(PlanRequest request) override;
    [[nodiscard]] RequestId clean(std::string plan_id, bool snapshot) override;
    void cancel(RequestId id) override;
    [[nodiscard]] std::vector<Event> poll() override;

private:
    std::unique_ptr<Backend> current_;
    std::vector<std::thread> retiring_;
};

}  // namespace house::gui

#endif  // HOUSE_GUI_SWITCHING_BACKEND_HPP
