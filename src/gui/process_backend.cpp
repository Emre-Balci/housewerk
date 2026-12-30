#include "gui/process_backend.hpp"

#include <chrono>
#include <utility>

#include "core/text.hpp"
#include "platform/child_process.hpp"
#include "server/client.hpp"
#include "server/serve.hpp"
#include "takt/time/clock.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr std::chrono::milliseconds kReadStep{100};
/// Lines one server sends in a backend's life: the bound of the I/O loop, far beyond any session.
constexpr std::uint64_t kMaxLines{1000000000U};
constexpr const char* kPkexec{"/usr/bin/pkexec"};

[[nodiscard]] Event error_event(const RequestId id, std::string message) {
    Event event{};
    event.kind = EventKind::kError;
    event.request = id;
    event.message = std::move(message);
    return event;
}

/// Reads a server event (what a request reports while it runs) into @p event. @return false for an event this
/// window does not know.
[[nodiscard]] bool progress_event(server::ServerMessage& message, Event& event) {
    bool known{true};
    if (message.event == "started") {
        event.kind = EventKind::kScanStarted;
        event.items = std::move(message.items);
    } else if (message.event == "measured") {
        event.kind = EventKind::kMeasured;
        event.index = message.index;
        event.measurement = std::move(message.measurement);
    } else if (message.event == "snapshot") {
        event.kind = EventKind::kSnapshotStarted;
        event.message = std::move(message.program);
    } else if (message.event == "item-started") {
        event.kind = EventKind::kItemStarted;
        event.message = std::move(message.item_id);
    } else if ((message.event == "cleaned") && !message.summary.items.empty()) {
        event.kind = EventKind::kItemCleaned;
        event.result = std::move(message.summary.items.front());
    } else {
        known = false;
    }
    return known;
}

/// @return what the window says when @p command's server ended before its hello.
[[nodiscard]] std::string start_failure(const ProcessCommand& command) {
    if (!command.failure.empty()) {
        return command.failure;
    }
    return fill(tr("{0} did not start (declined, or not allowed)"), {command.label});
}

}  // namespace

ProcessCommand pkexec_command(const std::string& program) {
    ProcessCommand command{};
    command.arguments = {kPkexec, program, "serve", "--stdio"};
    // pkexec gives the program a clean environment of its own; it needs only these to find the person's session.
    const platform::Variables mine{platform::process_variables()};
    for (const char* const name : {"PATH", "DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR", "LANG"}) {
        const auto found{mine.find(name)};
        if (found != mine.end()) {
            command.environment.insert(*found);
        }
    }
    command.label = std::string{tr("root via pkexec")};
    return command;
}

ProcessBackend::ProcessBackend(ProcessCommand command) : command_{std::move(command)} {
    io_ = std::thread{[this]() { run(); }};
}

ProcessBackend::~ProcessBackend() {
    {
        const std::scoped_lock lock{mutex_};
        outgoing_.push_back(server::encode_shutdown_request(next_id_));
    }
    stopping_.store(true);
    if (io_.joinable()) {
        io_.join();
    }
}

RequestId ProcessBackend::next_id() {
    const RequestId id{next_id_};
    ++next_id_;
    return id;
}

RequestId ProcessBackend::send(const Pending kind, std::string line, const RequestId id) {
    const std::scoped_lock lock{mutex_};
    pending_[id] = kind;
    outgoing_.push_back(std::move(line));
    return id;
}

RequestId ProcessBackend::scan(ScanRequest request) {
    RequestId id{0U};
    {
        const std::scoped_lock lock{mutex_};
        id = next_id();
    }
    return send(Pending::kScan, server::encode_scan_request(id, request.groups), id);
}

RequestId ProcessBackend::plan(PlanRequest request) {
    RequestId id{0U};
    {
        const std::scoped_lock lock{mutex_};
        id = next_id();
    }
    return send(Pending::kPlan, server::encode_plan_request(id, request.item_ids, request.dry_run, request.trash), id);
}

RequestId ProcessBackend::clean(std::string plan_id, const bool snapshot) {
    RequestId id{0U};
    {
        const std::scoped_lock lock{mutex_};
        id = next_id();
    }
    return send(Pending::kClean, server::encode_clean_request(id, plan_id, snapshot), id);
}

void ProcessBackend::cancel(const RequestId id) {
    RequestId own{0U};
    {
        const std::scoped_lock lock{mutex_};
        own = next_id();
    }
    static_cast<void>(send(Pending::kQuiet, server::encode_cancel_request(own, id), own));
}

std::vector<Event> ProcessBackend::poll() {
    std::vector<Event> taken{};
    const std::scoped_lock lock{mutex_};
    taken.swap(events_);
    return taken;
}

void ProcessBackend::emit(Event event) {
    const std::scoped_lock lock{mutex_};
    events_.push_back(std::move(event));
}

void ProcessBackend::translate(const std::string& line) {
    server::ServerMessage message{};
    if (!takt::is_ok(server::decode_server_message(line, message))) {
        emit(error_event(0U, std::string{tr("the engine sent a line this window does not understand")}));
        return;
    }
    Pending kind{Pending::kQuiet};
    {
        const std::scoped_lock lock{mutex_};
        const auto found{pending_.find(message.id)};
        if (found != pending_.end()) {
            kind = found->second;
            if ((message.kind == server::MessageKind::kResult) || (message.kind == server::MessageKind::kError)) {
                pending_.erase(found);
            }
        }
    }
    if (kind == Pending::kQuiet) {
        return;  // a cancel's answer, or a request this window no longer waits for
    }
    Event event{};
    event.request = message.id;
    if (message.kind == server::MessageKind::kEvent) {
        if (!progress_event(message, event)) {
            return;  // an event of a newer server: nothing to show
        }
    } else if (message.kind == server::MessageKind::kError) {
        event = error_event(message.id, message.error_message.empty() ? message.error_code : message.error_message);
        if ((kind == Pending::kClean) && (message.error_code == "snapshot-failed")) {
            event.kind = EventKind::kSnapshotFailed;  // nothing was cleaned and the server kept the plan
        }
    } else if (kind == Pending::kScan) {
        event.kind = EventKind::kScanDone;
        event.cancelled = message.cancelled;
    } else if ((kind == Pending::kPlan) && message.has_plan) {
        event.kind = EventKind::kPlanReady;
        event.plan = std::move(message.plan);
    } else if ((kind == Pending::kClean) && message.has_summary) {
        event.kind = EventKind::kCleanDone;
        event.summary = std::move(message.summary);
    } else {
        event = error_event(message.id, std::string{tr("the engine's answer is missing its result")});
    }
    emit(std::move(event));
}

void ProcessBackend::run() {
    platform::ChildProcess child{};
    if (!takt::is_ok(child.start(command_.arguments, command_.environment))) {
        emit(error_event(0U, fill(tr("could not start {0}"), {command_.arguments.front()})));
        return;
    }
    // The hello: the server is up (and, through pkexec, the person typed the password).
    std::string line{};
    takt::Status status{takt::Status::kTimeout};
    const takt::TimePoint deadline{takt::MonotonicClock::now() + std::chrono::seconds{command_.hello_seconds}};
    while ((status == takt::Status::kTimeout) && !stopping_.load() && (takt::MonotonicClock::now() < deadline)) {
        status = child.read_line(kReadStep, line);
    }
    server::ServerMessage hello{};
    if (!takt::is_ok(status) || !takt::is_ok(server::decode_server_message(line, hello)) ||
        (hello.kind != server::MessageKind::kHello) || (hello.protocol != server::kProtocol)) {
        if (!stopping_.load()) {
            emit(error_event(0U, (status == takt::Status::kOk)
                                     ? std::string{tr("the engine speaks another protocol: update Housewerk")}
                                     : start_failure(command_)));
        }
        child.terminate();
        return;
    }
    Event ready{};
    ready.kind = EventKind::kReady;
    ready.info.label = command_.label;
    ready.info.uid = hello.uid;
    ready.info.root = hello.uid == 0U;
    ready.info.host = hello.host;
    ready.info.snapshot_tool = hello.snapshot_tool;
    ready.info.snapshot_program = hello.snapshot_program;
    emit(std::move(ready));

    bool alive{true};
    for (std::uint64_t round{0U}; alive && (round < kMaxLines); ++round) {
        std::deque<std::string> lines{};
        {
            const std::scoped_lock lock{mutex_};
            lines.swap(outgoing_);
        }
        for (const std::string& request : lines) {
            alive = alive && takt::is_ok(child.write_line(request));
        }
        if (stopping_.load()) {
            break;
        }
        status = child.read_line(kReadStep, line);
        if (status == takt::Status::kOk) {
            translate(line);
        } else if (status != takt::Status::kTimeout) {
            alive = false;
        } else {
            // Nothing this time: write what was queued meanwhile.
        }
    }
    if (!alive && !stopping_.load()) {
        emit(error_event(0U, fill(tr("the engine ({0}) ended"), {command_.label})));
    }
    child.terminate();
}

}  // namespace house::gui
