/// @file process_backend.hpp
/// @brief The engine in another process: `housewerk serve --stdio`, started directly, through pkexec (root) or ssh
///        (another machine), driven over the server protocol (docs/ARCHITECTURE.md, 4.7). One I/O thread owns the child:
///        it writes the queued requests and reads the server's lines into events, so the window's thread never
///        waits on the pipe.

#ifndef HOUSE_GUI_PROCESS_BACKEND_HPP
#define HOUSE_GUI_PROCESS_BACKEND_HPP

#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "gui/backend.hpp"
#include "platform/environment.hpp"

namespace house::gui {

struct ProcessCommand final {
    std::vector<std::string> arguments;  ///< arguments[0] absolute: housewerk, pkexec or ssh
    platform::Variables environment;
    std::string label;  ///< "root via pkexec"
    /// How long the server may take to say hello: pkexec waits for the person to type a password.
    std::uint32_t hello_seconds{300U};
    /// What the window says when the server ends before its hello; empty: "<label> did not start (declined, or not
    /// allowed)", which fits pkexec.
    std::string failure;
};

/// @return the command that runs @p program's server as root through pkexec, with what pkexec needs of this
///         process's environment (the polkit agent finds the session by itself).
[[nodiscard]] ProcessCommand pkexec_command(const std::string& program);

class ProcessBackend final : public Backend {
public:
    /// Starts @p command on the I/O thread; kReady comes with the server's hello, or kError (request 0) when it
    /// cannot start or ends first (the person declined the password).
    explicit ProcessBackend(ProcessCommand command);
    /// Asks the server to shut down, then ends it (closing its input, then signals): may wait a few seconds.
    ~ProcessBackend() override;
    ProcessBackend(const ProcessBackend&) = delete;
    ProcessBackend& operator=(const ProcessBackend&) = delete;
    ProcessBackend(ProcessBackend&&) = delete;
    ProcessBackend& operator=(ProcessBackend&&) = delete;

    [[nodiscard]] RequestId scan(ScanRequest request) override;
    [[nodiscard]] RequestId plan(PlanRequest request) override;
    [[nodiscard]] RequestId clean(std::string plan_id, bool snapshot) override;
    void cancel(RequestId id) override;
    [[nodiscard]] std::vector<Event> poll() override;

private:
    enum class Pending : std::uint8_t { kScan, kPlan, kClean, kQuiet };

    RequestId send(Pending kind, std::string line, RequestId id);
    [[nodiscard]] RequestId next_id();
    void run();
    void emit(Event event);
    void translate(const std::string& line);

    ProcessCommand command_;
    std::mutex mutex_;
    std::deque<std::string> outgoing_;
    std::map<RequestId, Pending> pending_;
    std::vector<Event> events_;
    RequestId next_id_{1U};
    std::atomic<bool> stopping_{false};
    std::thread io_;
};

}  // namespace house::gui

#endif  // HOUSE_GUI_PROCESS_BACKEND_HPP
