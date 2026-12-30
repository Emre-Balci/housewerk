#include "features/fleet/fleet_job.hpp"

#include <algorithm>
#include <utility>

#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"

namespace house::fleet {

using core::fill;
using core::tr;

FleetJob::FleetJob(std::function<std::vector<std::string>()> load_recent, std::string ssh_program)
    : load_recent_{std::move(load_recent)}, ssh_program_{std::move(ssh_program)} {}

FleetJob::~FleetJob() {
    stop();
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool FleetJob::begin(std::function<void()> task) {
    {
        const std::scoped_lock lock{mutex_};
        if (busy_) {
            return false;
        }
        busy_ = true;
    }
    // The previous task's thread has finished (busy_ was false), so joining it does not wait.
    if (thread_.joinable()) {
        thread_.join();
    }
    cancel_.store(false);
    thread_ = std::thread{[this, task = std::move(task)]() {
        task();
        const std::scoped_lock lock{mutex_};
        busy_ = false;
    }};
    return true;
}

bool FleetJob::load_recent() {
    return begin([this]() {
        std::vector<std::string> recent{load_recent_ ? load_recent_() : std::vector<std::string>{}};
        const std::scoped_lock lock{mutex_};
        view_.recent = std::move(recent);
        view_.recent_loaded = true;
    });
}

bool FleetJob::start(FleetRequest request) {
    return begin([this, request = std::move(request)]() { ask(request); });
}

void FleetJob::stop() noexcept {
    cancel_.store(true);
}

bool FleetJob::busy() const {
    const std::scoped_lock lock{mutex_};
    return busy_;
}

FleetView FleetJob::view() const {
    const std::scoped_lock lock{mutex_};
    return view_;
}

void FleetJob::ask(const FleetRequest& request) {
    FleetOptions options{};
    std::vector<std::string> problems{};
    parse_host_list(request.servers, options.hosts, problems);
    if (!request.hosts_file.empty()) {
        if (request.hosts_file.front() != '/') {
            problems.push_back(fill(tr("{0}: give the hosts file's whole path"), {request.hosts_file}));
        } else {
            const Expected<std::string> text{core::read_small_file(request.hosts_file, kMaxHostsFileBytes)};
            if (text.has_value()) {
                parse_hosts(text.value(), options.hosts, problems);
            } else {
                problems.push_back(fill(tr("the hosts file {0} could not be read ({1})"),
                                        {request.hosts_file, takt::to_string(text.status())}));
            }
        }
    }
    if (problems.empty() && options.hosts.empty()) {
        problems.emplace_back(tr("name the servers, or give a hosts file"));
    }
    if (!problems.empty()) {
        const std::scoped_lock lock{mutex_};
        view_.problems = std::move(problems);
        return;
    }
    options.sudo = request.sudo;
    options.parallel = std::min(std::max(request.parallel, std::size_t{1U}), kMaxParallel);
    options.ssh_program = ssh_program_;
    options.environment = ssh_environment(platform::process_variables());
    options.cancel = &cancel_;
    std::vector<HostResult> results{run_fleet(options)};
    const std::scoped_lock lock{mutex_};
    view_.problems.clear();
    view_.results = std::move(results);
    view_.cancelled = cancel_.load();
    ++view_.runs;
}

}  // namespace house::fleet
