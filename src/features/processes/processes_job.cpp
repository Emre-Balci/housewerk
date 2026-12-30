#include "features/processes/processes_job.hpp"

#include <utility>

#include "features/processes/packages.hpp"
#include "features/processes/sample.hpp"
#include "takt/time/clock.hpp"

namespace house::processes {

namespace {

constexpr double kNanosecondsPerSecond{1.0e9};

}  // namespace

ProcessesJob::ProcessesJob(platform::SystemRoots roots, const EndContext context)
    : roots_{std::move(roots)}, context_{context} {}

ProcessesJob::~ProcessesJob() {
    cancel_.store(true);
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool ProcessesJob::check(const std::uint32_t seconds) {
    if (!begin(JobKind::kChecking, seconds)) {
        return false;
    }
    thread_ = std::thread{[this, seconds]() { work_check(seconds); }};
    return true;
}

bool ProcessesJob::end(const std::int32_t pid, const std::uint64_t start_ticks, const std::chrono::milliseconds grace) {
    if (!begin(JobKind::kEnding, 0U)) {
        return false;
    }
    thread_ = std::thread{[this, pid, start_ticks, grace]() { work_end(pid, start_ticks, grace); }};
    return true;
}

bool ProcessesJob::send(const std::int32_t pid, const std::uint64_t start_ticks, const Signal signal,
                        const std::chrono::milliseconds grace) {
    if (!begin(JobKind::kEnding, 0U)) {
        return false;
    }
    thread_ = std::thread{[this, pid, start_ticks, signal, grace]() { work_send(pid, start_ticks, signal, grace); }};
    return true;
}

bool ProcessesJob::ask(const std::int32_t pid) {
    if (!begin(JobKind::kAsking, 0U)) {
        return false;
    }
    thread_ = std::thread{[this, pid]() { work_ask(pid); }};
    return true;
}

void ProcessesJob::cancel() noexcept {
    cancel_.store(true);
}

bool ProcessesJob::busy() const {
    const std::scoped_lock lock{mutex_};
    return running_ != JobKind::kNone;
}

JobView ProcessesJob::view() const {
    const std::scoped_lock lock{mutex_};
    JobView copy{view_};
    copy.running = running_;
    copy.seconds = seconds_;
    if (running_ != JobKind::kNone) {
        copy.elapsed = static_cast<double>((takt::MonotonicClock::now() - started_).count()) / kNanosecondsPerSecond;
    }
    return copy;
}

bool ProcessesJob::begin(const JobKind kind, const std::uint32_t seconds) {
    {
        const std::scoped_lock lock{mutex_};
        if (running_ != JobKind::kNone) {
            return false;
        }
        running_ = kind;
        seconds_ = seconds;
        started_ = takt::MonotonicClock::now();
    }
    cancel_.store(false);
    // The previous action's thread has finished (running_ was none), so joining it does not wait.
    if (thread_.joinable()) {
        thread_.join();
    }
    return true;
}

void ProcessesJob::work_check(const std::uint32_t seconds) {
    const Sample sample{take_sample(roots_, SnapshotOptions{}, seconds, &cancel_)};
    PackageLookup packages{};
    RuleContext rules{};
    rules.uid = context_.self_uid;
    rules.root = context_.root;
    rules.self_pid = context_.self_pid;
    rules.owner = [&packages](const std::string& path) { return packages.owner(path); };
    std::vector<Finding> findings{processes::check(sample, rules, Thresholds{})};
    std::vector<std::uint64_t> starts{};
    starts.reserve(findings.size());
    for (const Finding& finding : findings) {
        std::uint64_t start{0U};
        for (const ProcessSample& process : sample.processes) {
            if (!finding.pids.empty() && (process.facts.pid == finding.pids.front())) {
                start = process.facts.start_ticks;
            }
        }
        starts.push_back(start);
    }
    CheckSummary summary{};
    summary.seconds = sample.seconds;
    summary.processes = sample.processes.size();
    summary.root = context_.root;
    summary.has_sockets = sample.has_sockets;
    const bool cancelled{cancel_.load()};
    const std::scoped_lock lock{mutex_};
    view_.findings = std::move(findings);
    view_.start_ticks = std::move(starts);
    view_.summary = summary;
    view_.cancelled = cancelled;
    ++view_.checks;
    running_ = JobKind::kNone;
}

void ProcessesJob::work_ask(const std::int32_t pid) {
    EndFacts facts{};
    const bool found{read_end_facts(roots_, pid, context_.self_pid, context_.self_uid, context_.root, facts)};
    std::string why{found ? refusal(facts) : std::string{}};
    const std::scoped_lock lock{mutex_};
    view_.asked_pid = pid;
    view_.asked_gone = !found;
    view_.refusal = std::move(why);
    ++view_.asks;
    running_ = JobKind::kNone;
}

void ProcessesJob::work_end(const std::int32_t pid, const std::uint64_t start_ticks,
                            const std::chrono::milliseconds grace) {
    EndResult result{end_process(roots_, context_, pid, start_ticks, grace)};
    const std::scoped_lock lock{mutex_};
    view_.ended = std::move(result);
    ++view_.ends;
    running_ = JobKind::kNone;
}

void ProcessesJob::work_send(const std::int32_t pid, const std::uint64_t start_ticks, const Signal signal,
                             const std::chrono::milliseconds grace) {
    EndResult result{send_signal(roots_, context_, pid, start_ticks, signal, grace)};
    const std::scoped_lock lock{mutex_};
    view_.ended = std::move(result);
    ++view_.ends;
    running_ = JobKind::kNone;
}

}  // namespace house::processes
