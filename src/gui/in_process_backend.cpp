#include "gui/in_process_backend.hpp"

#include <utility>

#include "core/engine/cleaner.hpp"
#include "core/engine/planner.hpp"
#include "core/engine/scan.hpp"
#include "core/store/history.hpp"
#include "core/store/log.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"
#include "server/worker.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

/// The most plans kept for a later clean; the oldest go first.
constexpr std::size_t kMaxPlans{16U};
/// Jobs one backend runs in its life: far beyond any session of a person, the bound of the worker's loop.
constexpr std::uint64_t kMaxJobs{100000000U};

/// Sends `kMeasured` events from the scan's worker threads.
class ScanEvents final : public core::ScanObserver {
public:
    ScanEvents(const RequestId id, std::function<void(Event)> emit) : id_{id}, emit_{std::move(emit)} {}
    void measured(const std::size_t index, const core::Item& item, const core::Measurement& measurement) override {
        static_cast<void>(item);
        Event event{};
        event.kind = EventKind::kMeasured;
        event.request = id_;
        event.index = index;
        event.measurement = measurement;
        emit_(std::move(event));
    }

private:
    RequestId id_;
    std::function<void(Event)> emit_;
};

/// Sends `kItemCleaned` events while a clean runs.
class CleanEvents final : public core::CleanObserver {
public:
    CleanEvents(const RequestId id, std::function<void(Event)> emit) : id_{id}, emit_{std::move(emit)} {}
    void started(const core::ItemPlan& plan) override {
        Event event{};
        event.kind = EventKind::kItemStarted;
        event.request = id_;
        event.message = plan.item_id;
        emit_(std::move(event));
    }
    void finished(const core::ItemResult& result) override {
        Event event{};
        event.kind = EventKind::kItemCleaned;
        event.request = id_;
        event.result = result;
        emit_(std::move(event));
    }

private:
    RequestId id_;
    std::function<void(Event)> emit_;
};

[[nodiscard]] Event error_event(const RequestId id, std::string message) {
    Event event{};
    event.kind = EventKind::kError;
    event.request = id;
    event.message = std::move(message);
    return event;
}

}  // namespace

InProcessBackend::InProcessBackend(Opener opener, std::string program)
    : opener_{std::move(opener)}, program_{std::move(program)} {
    worker_ = std::thread{[this]() { work(); }};
}

InProcessBackend::~InProcessBackend() {
    {
        const std::scoped_lock lock{mutex_};
        stopping_ = true;
        jobs_.clear();
    }
    cancel_.store(true);
    wake_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

RequestId InProcessBackend::enqueue(std::function<void(RequestId)> run) {
    const std::scoped_lock lock{mutex_};
    const RequestId id{next_id_};
    ++next_id_;
    jobs_.push_back(Job{id, std::move(run)});
    wake_.notify_one();
    return id;
}

RequestId InProcessBackend::scan(ScanRequest request) {
    return enqueue([this, request = std::move(request)](const RequestId id) { run_scan(id, request); });
}

RequestId InProcessBackend::plan(PlanRequest request) {
    return enqueue([this, request = std::move(request)](const RequestId id) { run_plan(id, request); });
}

RequestId InProcessBackend::clean(std::string plan_id, const bool snapshot) {
    return enqueue(
        [this, plan_id = std::move(plan_id), snapshot](const RequestId id) { run_clean(id, plan_id, snapshot); });
}

void InProcessBackend::cancel(const RequestId id) {
    const std::scoped_lock lock{mutex_};
    if (running_ == id) {
        cancel_.store(true);
    }
    for (auto it{jobs_.begin()}; it != jobs_.end(); ++it) {
        if (it->id == id) {
            jobs_.erase(it);
            events_.push_back(error_event(id, std::string{tr("cancelled before it started")}));
            break;
        }
    }
}

std::vector<Event> InProcessBackend::poll() {
    std::vector<Event> taken{};
    const std::scoped_lock lock{mutex_};
    taken.swap(events_);
    return taken;
}

void InProcessBackend::emit(Event event) {
    const std::scoped_lock lock{mutex_};
    events_.push_back(std::move(event));
}

void InProcessBackend::work() {
    std::string error{};
    session_ = opener_(error);
    if (session_ == nullptr) {
        emit(error_event(0U, error.empty() ? std::string{tr("the engine could not be opened")} : error));
        return;
    }
    snapshot_ = core::find_snapshot_tool();
    Event ready{};
    ready.kind = EventKind::kReady;
    ready.info.snapshot_tool = std::string{core::snapshot_tool_name(snapshot_.tool)};
    ready.info.snapshot_program = (snapshot_.tool == core::SnapshotTool::kNone) ? std::string{} : snapshot_.program;
    ready.info.label = std::string{tr("this computer")};
    ready.info.uid = session_->catalog().identity.effective_uid;
    ready.info.root = session_->catalog().identity.is_root();
    ready.info.host = platform::host_name();
    emit(std::move(ready));

    for (std::uint64_t round{0U}; round < kMaxJobs; ++round) {
        Job job{};
        {
            std::unique_lock<std::mutex> lock{mutex_};
            wake_.wait(lock, [this]() noexcept { return stopping_ || !jobs_.empty(); });
            if (stopping_) {
                break;
            }
            job = std::move(jobs_.front());
            jobs_.pop_front();
            running_ = job.id;
            cancel_.store(false);
        }
        job.run(job.id);
        const std::scoped_lock lock{mutex_};
        running_ = 0U;
    }
}

void InProcessBackend::run_scan(const RequestId id, const ScanRequest& request) {
    std::vector<core::Item> items{};
    for (const core::Item& item : session_->items()) {
        bool wanted{request.groups.empty()};
        for (const core::Group group : request.groups) {
            wanted = wanted || (item.group == group);
        }
        if (wanted) {
            items.push_back(item);
        }
    }
    Event started{};
    started.kind = EventKind::kScanStarted;
    started.request = id;
    // Copy-construct and move in, rather than copy-assign into the empty vector: GCC 15 inlines the copy-assignment
    // and reports a false -Wnull-dereference inside libstdc++.
    started.items = std::vector<core::Item>{items};
    emit(std::move(started));
    ScanEvents events{id, [this](Event event) { emit(std::move(event)); }};
    const core::ScanResult result{
        core::scan(items, session_->registries(), session_->engine_context(&cancel_), core::ScanOptions{}, &events)};
    Event done{};
    done.kind = EventKind::kScanDone;
    done.request = id;
    done.cancelled = result.cancelled || result.timed_out;
    emit(std::move(done));
}

void InProcessBackend::run_plan(const RequestId id, const PlanRequest& request) {
    std::vector<std::size_t> indexes{};
    for (const std::string& item_id : request.item_ids) {
        const std::size_t index{session_->find_item(item_id)};
        if (index < session_->items().size()) {
            indexes.push_back(index);
        }
    }
    core::PlanOptions options{};
    options.interactive = true;  // a person ticked these items
    options.named_items = request.item_ids;
    options.dry_run = request.dry_run;
    options.use_trash = request.trash;
    Expected<core::Plan> made{core::make_plan(session_->items(), indexes, session_->registries(), session_->guards(),
                                              session_->engine_context(&cancel_), options)};
    if (!made.has_value()) {
        emit(error_event(id, std::string{tr("the plan could not be made")}));
        return;
    }
    Event ready{};
    ready.kind = EventKind::kPlanReady;
    ready.request = id;
    ready.plan = made.take();
    if (plans_.size() >= kMaxPlans) {
        auto oldest{plans_.begin()};
        for (auto it{plans_.begin()}; it != plans_.end(); ++it) {
            if (it->second.created_unix < oldest->second.created_unix) {
                oldest = it;
            }
        }
        plans_.erase(oldest);
    }
    plans_[ready.plan.id] = ready.plan;
    emit(std::move(ready));
}

void InProcessBackend::run_clean(const RequestId id, const std::string& plan_id, const bool snapshot) {
    const auto found{plans_.find(plan_id)};
    if (found == plans_.end()) {
        emit(error_event(id, std::string{tr("no plan with this id was made here, or it was used already")}));
        return;
    }
    // A snapshot comes first, and only for a plan that touches the system (what `housewerk clean --snapshot` does).
    // The plan stays until the snapshot is taken, so a failed snapshot can be tried again.
    if (snapshot && !found->second.dry_run) {
        if (core::plan_touches_system(found->second, core::system_item_ids(session_->items()))) {
            Event started{};
            started.kind = EventKind::kSnapshotStarted;
            started.request = id;
            started.message = snapshot_.program;
            emit(std::move(started));
            std::string message{};
            const takt::Status taken{snapshot_.tool == core::SnapshotTool::kNone
                                         ? takt::Status::kNotFound
                                         : core::take_snapshot(snapshot_, "before cleaning with Housewerk", message)};
            if (!takt::is_ok(taken)) {
                Event failed{};
                failed.kind = EventKind::kSnapshotFailed;
                failed.request = id;
                failed.message = (snapshot_.tool == core::SnapshotTool::kNone)
                                     ? std::string{tr("no snapshot tool is set up, so nothing was cleaned")}
                                     : fill(tr("the snapshot failed, so nothing was cleaned: {0}"), {message});
                emit(std::move(failed));
                return;
            }
        }
    }
    const core::Plan plan{std::move(found->second)};
    plans_.erase(found);
    server::WorkerRunner worker{program_};
    CleanEvents events{id, [this](Event event) { emit(std::move(event)); }};
    core::CleanOptions options{};
    options.runner = program_.empty() ? nullptr : &worker;
    options.observer = &events;
    core::Summary summary{};
    const takt::Status status{core::clean(plan, session_->items(), session_->registries(), session_->guards(),
                                          session_->engine_context(&cancel_), options, summary)};
    if (!takt::is_ok(status)) {
        emit(
            error_event(id, std::string{(status == takt::Status::kTimeout) ? tr("the plan expired: plan again")
                                                                           : tr("the plan could not be carried out")}));
        return;
    }
    const core::StoreLocations& locations{session_->locations()};
    const std::string user{session_->catalog().users.empty() ? std::string{"root"}
                                                             : session_->catalog().users.front().account.name};
    core::History history{locations.history_file};
    static_cast<void>(history.append(core::make_history_entry(summary, plan.id, user, false)));
    core::Log log{locations.log_dir};
    log.write(core::LogLevel::kInfo, "window: cleaned plan " + plan.id);
    Event done{};
    done.kind = EventKind::kCleanDone;
    done.request = id;
    done.summary = std::move(summary);
    emit(std::move(done));
}

}  // namespace house::gui
