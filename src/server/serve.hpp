/// @file serve.hpp
/// @brief `housewerk serve --stdio`: the engine for a window in another process (docs/ARCHITECTURE.md, 4.6 and 4.7).
///
/// JSON Lines both ways. The server first writes `{"type":"hello","protocol":1,"version":..,"uid":..,"host":..,
/// "snapshot_tool":..,"snapshot_program":..}` (the tool empty when none is set up).
/// Each request is `{"id":N,"method":"...","params":{...}}`; the server answers with zero or more events
/// `{"id":N,"event":"...",...}` and then `{"id":N,"result":{...}}` or `{"id":N,"error":{"code":..,"message":..}}`.
/// Methods:
/// - `scan` {groups?, tags?}: event `started` {"items"} (what it measures), then `measured` {"index","item"} as items
///   finish; result as `housewerk scan --json`.
/// - `plan` {items: [ids], dry_run?, trash?}: result as `housewerk plan --json`. The server keeps the plan.
/// - `clean` {plan_id, snapshot?}: carries out a plan **this server made** (a plan sent by the client is never
///   trusted); with snapshot, and when the plan touches the system, event `snapshot` {"program"} and the snapshot
///   first (failing: error `snapshot-failed`, nothing cleaned, the plan kept); events `item-started` {"item_id"} and
///   `cleaned` {"summary"} per item; result `{"schema":1,"summary":{...}}`; the plan is used once.
/// - `cancel` {id}: cancels the running request `id` (read while it runs).
/// - `shutdown`: answers, then the server ends.
/// Anything else is refused with `unknown-method`. Requests run one at a time, in order.

#ifndef HOUSE_SERVER_SERVE_HPP
#define HOUSE_SERVER_SERVE_HPP

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

#include "core/engine/session.hpp"
#include "core/engine/snapshot.hpp"
#include "core/model/plan.hpp"

namespace house::server {

inline constexpr std::uint32_t kProtocol{1U};

/// One request, as read from a line.
struct Request final {
    std::uint64_t id{0U};
    std::string method;
    std::string params;  ///< the params object's JSON text ("{}" when absent)
};

/// Parses one request line. @return kOk; kInvalidArgument when it is not a request (no id, no method).
[[nodiscard]] takt::Status parse_request(std::string_view line, Request& request);

class Server final {
public:
    /// Writes one line (without its newline); called from the request's thread and from scan workers, under a lock.
    using Output = std::function<void(std::string_view)>;

    /// @p session: the engine; @p program: Housewerk's own executable, for the per-user worker (empty: none);
    /// @p cancel: the flag a `cancel` request sets (the reading thread sets it at once, see serve_stdio()).
    Server(core::Session& session, Output output, std::string program, std::atomic<bool>& cancel);

    /// @return the hello line. Looks for the snapshot tool (once: it runs snapper or looks for Timeshift).
    [[nodiscard]] std::string hello();

    /// Handles one request line completely (events, then its result or error). The cancel flag is cleared before a
    /// request starts. @return false after `shutdown`.
    bool handle(std::string_view line);

private:
    void write(const std::string& line);
    void answer_error(std::uint64_t id, std::string_view code, std::string_view message);
    void scan(const Request& request);
    void plan(const Request& request);
    void clean(const Request& request);
    /// Takes the snapshot a clean of @p plan asked for, when it touches the system. @return false (answered with
    /// `snapshot-failed`) when one was needed and could not be taken.
    [[nodiscard]] bool snapshot_before(std::uint64_t id, const core::Plan& plan);

    core::Session* session_;
    Output output_;
    std::string program_;
    std::mutex output_mutex_;
    std::atomic<bool>* cancel_;
    std::map<std::string, core::Plan> plans_;
    core::SnapshotSetup snapshot_;
    bool snapshot_known_{false};
};

/// Runs the server on stdin and stdout until shutdown or the end of stdin: a thread reads requests (handling
/// `cancel` at once), the calling thread carries them out. @return kOk, or kSystemError when stdout is gone.
[[nodiscard]] takt::Status serve_stdio(core::Session& session, const std::string& program,
                                       const std::atomic<bool>* interrupt);

}  // namespace house::server

#endif  // HOUSE_SERVER_SERVE_HPP
