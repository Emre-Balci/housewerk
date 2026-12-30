#include "server/serve.hpp"

#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include "core/engine/cleaner.hpp"
#include "core/engine/planner.hpp"
#include "core/engine/scan.hpp"
#include "core/json_text.hpp"
#include "core/store/history.hpp"
#include "core/store/log.hpp"
#include "house/version.hpp"
#include "platform/environment.hpp"
#include "platform/output.hpp"
#include "server/shapes.hpp"
#include "server/worker.hpp"
#include "takt/json/json_reader.hpp"
#include "takt/json/json_writer.hpp"

namespace house::server {

namespace {

constexpr std::size_t kMaxListEntries{10000U};
/// Plans kept for a later `clean`: the oldest are dropped beyond this.
constexpr std::size_t kMaxPlans{16U};
constexpr std::size_t kMaxLine{std::size_t{16U} << 20U};

/// The params of a request, read as the members it may have.
struct Params final {
    std::vector<std::string> groups;
    std::vector<std::string> tags;
    std::vector<std::string> items;
    std::string plan_id;
    bool dry_run{false};
    bool trash{false};
    bool snapshot{false};
};

[[nodiscard]] takt::Status parse_params(const std::string& json, Params& params) {
    takt::JsonReader reader{core::json_span(json)};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "groups")) {
            member = core::read_json_string_list(reader, params.groups, kMaxListEntries);
        } else if (core::json_name_is(name, "tags")) {
            member = core::read_json_string_list(reader, params.tags, kMaxListEntries);
        } else if (core::json_name_is(name, "items")) {
            member = core::read_json_string_list(reader, params.items, kMaxListEntries);
        } else if (core::json_name_is(name, "plan_id")) {
            member = core::read_json_string(reader, params.plan_id);
        } else if (core::json_name_is(name, "dry_run")) {
            member = reader.read_bool(params.dry_run);
        } else if (core::json_name_is(name, "trash")) {
            member = reader.read_bool(params.trash);
        } else if (core::json_name_is(name, "snapshot")) {
            member = reader.read_bool(params.snapshot);
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    return status;
}

[[nodiscard]] bool contains(const std::vector<std::string>& names, const std::string_view name) {
    bool found{false};
    for (const std::string& candidate : names) {
        if (candidate == name) {
            found = true;
            break;
        }
    }
    return found;
}

/// Sends `measured` events as the scan's workers finish items.
class ScanEvents final : public core::ScanObserver {
public:
    ScanEvents(const std::uint64_t id, std::function<void(const std::string&)> send)
        : id_{id}, send_{std::move(send)} {}

    void measured(const std::size_t index, const core::Item& item, const core::Measurement& measurement) override {
        send_(core::write_json(0U, [&](takt::JsonWriter& writer) {
            writer.begin_object();
            writer.key("id");
            writer.unsigned_number(id_);
            writer.key("event");
            writer.string("measured");
            writer.key("index");
            writer.unsigned_number(index);
            writer.key("item");
            write_scan_item(writer, item, measurement);
            writer.end_object();
        }));
    }

private:
    std::uint64_t id_;
    std::function<void(const std::string&)> send_;
};

/// Sends `cleaned` events as items finish.
class CleanEvents final : public core::CleanObserver {
public:
    CleanEvents(const std::uint64_t id, std::function<void(const std::string&)> send,
                const std::vector<core::Item>& items)
        : id_{id}, send_{std::move(send)}, items_{&items} {}

    void started(const core::ItemPlan& plan) override {
        send_(core::write_json(0U, [&](takt::JsonWriter& writer) {
            writer.begin_object();
            writer.key("id");
            writer.unsigned_number(id_);
            writer.key("event");
            writer.string("item-started");
            writer.key("item_id");
            writer.string(plan.item_id);
            writer.end_object();
        }));
    }
    void finished(const core::ItemResult& result) override {
        core::Summary one{};
        one.items.push_back(result);
        send_(core::write_json(0U, [&](takt::JsonWriter& writer) {
            writer.begin_object();
            writer.key("id");
            writer.unsigned_number(id_);
            writer.key("event");
            writer.string("cleaned");
            writer.key("summary");
            write_summary(writer, one, *items_);
            writer.end_object();
        }));
    }

private:
    std::uint64_t id_;
    std::function<void(const std::string&)> send_;
    const std::vector<core::Item>* items_;
};

}  // namespace

takt::Status parse_request(const std::string_view line, Request& request) {
    Request read{};
    bool has_id{false};
    takt::JsonReader reader{core::json_span(line)};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "id")) {
            member = takt::read_unsigned(reader, read.id);
            has_id = true;
        } else if (core::json_name_is(name, "method")) {
            member = core::read_json_string(reader, read.method);
        } else if (core::json_name_is(name, "params")) {
            // Kept as text: each method reads the members it knows.
            const std::size_t before{reader.position()};
            member = reader.skip_value();
            if (takt::is_ok(member)) {
                std::string_view text{line.substr(before, reader.position() - before)};
                // The reader's position is before the white space ahead of the value.
                while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t') || (text.front() == '\n') ||
                                         (text.front() == '\r'))) {
                    text.remove_prefix(1U);
                }
                read.params = std::string{text};
            }
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    if (takt::is_ok(status) && (!has_id || read.method.empty())) {
        status = takt::Status::kInvalidArgument;
    }
    if (takt::is_ok(status)) {
        if (read.params.empty()) {
            read.params = "{}";
        }
        request = std::move(read);
    }
    return status;
}

Server::Server(core::Session& session, Output output, std::string program, std::atomic<bool>& cancel)
    : session_{&session}, output_{std::move(output)}, program_{std::move(program)}, cancel_{&cancel} {}

std::string Server::hello() {
    if (!snapshot_known_) {
        snapshot_ = core::find_snapshot_tool();
        snapshot_known_ = true;
    }
    const core::CatalogContext& catalog{session_->catalog()};
    return core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("type");
        writer.string("hello");
        writer.key("protocol");
        writer.unsigned_number(kProtocol);
        writer.key("version");
        writer.string(HOUSE_VERSION_STRING);
        writer.key("uid");
        writer.unsigned_number(catalog.identity.effective_uid);
        writer.key("host");
        writer.string(platform::host_name());
        writer.key("snapshot_tool");
        writer.string(core::snapshot_tool_name(snapshot_.tool));
        writer.key("snapshot_program");
        writer.string((snapshot_.tool == core::SnapshotTool::kNone) ? std::string{} : snapshot_.program);
        writer.end_object();
    });
}

void Server::write(const std::string& line) {
    const std::scoped_lock lock{output_mutex_};
    output_(line);
}

void Server::answer_error(const std::uint64_t id, const std::string_view code, const std::string_view message) {
    write(core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("id");
        writer.unsigned_number(id);
        writer.key("error");
        writer.begin_object();
        writer.key("code");
        writer.string(code);
        writer.key("message");
        writer.string(message);
        writer.end_object();
        writer.end_object();
    }));
}

bool Server::handle(const std::string_view line) {
    Request request{};
    if (!takt::is_ok(parse_request(line, request))) {
        answer_error(0U, "bad-request", R"(not a request: {"id":N,"method":"...","params":{...}})");
        return true;
    }
    cancel_->store(false);
    bool more{true};
    if (request.method == "scan") {
        scan(request);
    } else if (request.method == "plan") {
        plan(request);
    } else if (request.method == "clean") {
        clean(request);
    } else if ((request.method == "cancel") || (request.method == "shutdown")) {
        // A cancel was applied by the reading thread when it arrived; here it is only answered.
        write("{\"id\":" + std::to_string(request.id) + ",\"result\":{}}");
        more = request.method != "shutdown";
    } else {
        answer_error(request.id, "unknown-method", "this server has no method \"" + request.method + "\"");
    }
    return more;
}

void Server::scan(const Request& request) {
    Params params{};
    if (!takt::is_ok(parse_params(request.params, params))) {
        answer_error(request.id, "invalid-params", "scan takes groups and tags, lists of names");
        return;
    }
    std::vector<core::Item> chosen{};
    for (const core::Item& item : session_->items()) {
        const bool in_group{params.groups.empty() || contains(params.groups, core::group_name(item.group))};
        bool tagged{params.tags.empty()};
        for (const std::string& tag : params.tags) {
            tagged = tagged || item.has_tag(tag);
        }
        if (in_group && tagged) {
            chosen.push_back(item);
        }
    }
    // The items first, so a window lists them before any is measured.
    write(core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("id");
        writer.unsigned_number(request.id);
        writer.key("event");
        writer.string("started");
        writer.key("items");
        writer.begin_array();
        for (const core::Item& item : chosen) {
            write_item_info(writer, item);
        }
        writer.end_array();
        writer.end_object();
    }));
    ScanEvents events{request.id, [this](const std::string& event) { write(event); }};
    const core::ScanResult result{
        core::scan(chosen, session_->registries(), session_->engine_context(cancel_), core::ScanOptions{}, &events)};
    std::uint64_t total{0U};
    for (std::size_t index{0U}; index < chosen.size(); ++index) {
        if (chosen[index].count_in_total && result.measurements[index].has_content()) {
            total += result.measurements[index].bytes;
        }
    }
    write(core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("id");
        writer.unsigned_number(request.id);
        writer.key("result");
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("cancelled");
        writer.boolean(result.cancelled || result.timed_out);
        writer.key("items");
        writer.begin_array();
        for (std::size_t index{0U}; index < chosen.size(); ++index) {
            write_scan_item(writer, chosen[index], result.measurements[index]);
        }
        writer.end_array();
        writer.key("total_bytes");
        writer.unsigned_number(total);
        writer.end_object();
        writer.end_object();
    }));
}

void Server::plan(const Request& request) {
    Params params{};
    if (!takt::is_ok(parse_params(request.params, params)) || params.items.empty()) {
        answer_error(request.id, "invalid-params", "plan takes items (a list of item ids), dry_run and trash");
        return;
    }
    std::vector<std::size_t> indexes{};
    for (const std::string& id : params.items) {
        const std::size_t index{session_->find_item(id)};
        if (index == session_->items().size()) {
            answer_error(request.id, "unknown-item", "there is no item \"" + id + "\"");
            return;
        }
        indexes.push_back(index);
    }
    core::PlanOptions options{};
    options.interactive = true;  // a person ticked these items in a window
    options.named_items = params.items;
    options.dry_run = params.dry_run;
    options.use_trash = params.trash;
    Expected<core::Plan> made{core::make_plan(session_->items(), indexes, session_->registries(), session_->guards(),
                                              session_->engine_context(cancel_), options)};
    if (!made.has_value()) {
        answer_error(request.id, "plan-failed", "the plan could not be made");
        return;
    }
    core::Plan plan{made.take()};
    write(core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("id");
        writer.unsigned_number(request.id);
        writer.key("result");
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("plan");
        write_plan(writer, plan, session_->items());
        writer.end_object();
        writer.end_object();
    }));
    if (plans_.size() >= kMaxPlans) {
        auto oldest{plans_.begin()};
        for (auto it{plans_.begin()}; it != plans_.end(); ++it) {
            if (it->second.created_unix < oldest->second.created_unix) {
                oldest = it;
            }
        }
        plans_.erase(oldest);
    }
    std::string id{plan.id};
    plans_.emplace(std::move(id), std::move(plan));
}

void Server::clean(const Request& request) {
    Params params{};
    if (!takt::is_ok(parse_params(request.params, params)) || params.plan_id.empty()) {
        answer_error(request.id, "invalid-params", "clean takes plan_id (a plan this server made) and snapshot");
        return;
    }
    const auto found{plans_.find(params.plan_id)};
    if (found == plans_.end()) {
        // Only plans this server made are carried out: never one sent by the client.
        answer_error(request.id, "unknown-plan", "no plan with this id was made here (or it was used already)");
        return;
    }
    if (params.snapshot && !snapshot_before(request.id, found->second)) {
        return;  // the plan stays: the window may try again, or clean without a snapshot
    }
    const core::Plan plan{std::move(found->second)};
    plans_.erase(found);
    WorkerRunner worker{program_};
    CleanEvents events{request.id, [this](const std::string& event) { write(event); }, session_->items()};
    core::CleanOptions options{};
    options.runner = program_.empty() ? nullptr : &worker;
    options.observer = &events;
    core::Summary summary{};
    const takt::Status status{core::clean(plan, session_->items(), session_->registries(), session_->guards(),
                                          session_->engine_context(cancel_), options, summary)};
    if (!takt::is_ok(status)) {
        answer_error(request.id, (status == takt::Status::kTimeout) ? "plan-expired" : "clean-failed",
                     "the plan could not be carried out");
        return;
    }
    const core::StoreLocations& locations{session_->locations()};
    const std::string user{session_->catalog().users.empty() ? std::string{"root"}
                                                             : session_->catalog().users.front().account.name};
    core::History history{locations.history_file};
    static_cast<void>(history.append(core::make_history_entry(summary, plan.id, user, false)));
    core::Log log{locations.log_dir};
    log.write(core::LogLevel::kInfo,
              "serve: cleaned plan " + plan.id + ", freed " + std::to_string(summary.freed_bytes) + " bytes");
    write(core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("id");
        writer.unsigned_number(request.id);
        writer.key("result");
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("summary");
        write_summary(writer, summary, session_->items());
        writer.end_object();
        writer.end_object();
    }));
}

bool Server::snapshot_before(const std::uint64_t id, const core::Plan& plan) {
    if (plan.dry_run || !core::plan_touches_system(plan, core::system_item_ids(session_->items()))) {
        return true;
    }
    if (!snapshot_known_) {
        snapshot_ = core::find_snapshot_tool();
        snapshot_known_ = true;
    }
    if (snapshot_.tool == core::SnapshotTool::kNone) {
        answer_error(id, "snapshot-failed", "no snapshot tool is set up, so nothing was cleaned");
        return false;
    }
    write(core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("id");
        writer.unsigned_number(id);
        writer.key("event");
        writer.string("snapshot");
        writer.key("program");
        writer.string(snapshot_.program);
        writer.end_object();
    }));
    std::string message{};
    if (!takt::is_ok(core::take_snapshot(snapshot_, "before cleaning with Housewerk", message))) {
        answer_error(id, "snapshot-failed", "the snapshot failed, so nothing was cleaned: " + message);
        return false;
    }
    return true;
}

namespace {

/// What the reading thread and the serving thread share. Held by both through a shared_ptr: the reader may still
/// be blocked in read() when the server ends, and it must not touch freed memory when it wakes.
struct Channel final {
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<std::string> lines;
    bool closed{false};
    std::atomic<bool> cancel{false};
};

/// The most requests one connection may send: far more than a window sends in a day.
constexpr std::uint64_t kMaxRequests{100000000U};

void read_requests(const std::shared_ptr<Channel>& channel) {
    for (std::uint64_t count{0U}; count < kMaxRequests; ++count) {
        std::string line{};
        const takt::Status status{platform::read_line(STDIN_FILENO, kMaxLine, line)};
        if (status == takt::Status::kInterrupted) {
            continue;
        }
        if (!takt::is_ok(status)) {
            break;
        }
        Request request{};
        if (takt::is_ok(parse_request(line, request)) && (request.method == "cancel")) {
            channel->cancel.store(true);
        }
        const std::scoped_lock lock{channel->mutex};
        channel->lines.push_back(std::move(line));
        channel->ready.notify_one();
    }
    const std::scoped_lock lock{channel->mutex};
    channel->closed = true;
    channel->cancel.store(true);
    channel->ready.notify_one();
}

}  // namespace

takt::Status serve_stdio(core::Session& session, const std::string& program, const std::atomic<bool>* interrupt) {
    const auto channel{std::make_shared<Channel>()};
    bool output_gone{false};
    Server server{session,
                  [&output_gone](const std::string_view line) {
                      std::string text{line};
                      text += '\n';
                      output_gone = output_gone || !takt::is_ok(platform::write_all(STDOUT_FILENO, text));
                  },
                  program, channel->cancel};
    {
        std::string hello{server.hello()};
        hello += '\n';
        output_gone = !takt::is_ok(platform::write_all(STDOUT_FILENO, hello));
    }
    std::thread reader{[channel]() { read_requests(channel); }};
    reader.detach();
    bool running{true};
    for (std::uint64_t round{0U}; running && (round < kMaxRequests); ++round) {
        std::string line{};
        {
            std::unique_lock<std::mutex> lock{channel->mutex};
            const bool woke{channel->ready.wait_for(lock, std::chrono::milliseconds{200}, [&channel]() noexcept {
                return !channel->lines.empty() || channel->closed;
            })};
            if ((interrupt != nullptr) && interrupt->load()) {
                running = false;
            } else if (!woke) {
                continue;
            } else if (!channel->lines.empty()) {
                line = std::move(channel->lines.front());
                channel->lines.pop_front();
            } else {
                running = false;  // stdin closed and every request done
            }
        }
        if (running && !line.empty()) {
            running = server.handle(line) && !output_gone;
        }
    }
    return output_gone ? takt::Status::kSystemError : takt::Status::kOk;
}

}  // namespace house::server
