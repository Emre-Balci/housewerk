#include "features/processes/processes_watch_job.hpp"

#include <utility>

#include "core/clock.hpp"
#include "platform/proc.hpp"
#include "platform/process_files.hpp"

namespace house::processes {

namespace {

/// /etc/passwd of a large site.
constexpr std::size_t kMaxPasswdBytes{std::size_t{16U} << 20U};
constexpr std::uint64_t kDefaultTicks{100U};

}  // namespace

ProcessesWatchJob::ProcessesWatchJob(platform::SystemRoots roots) : roots_{std::move(roots)} {}

ProcessesWatchJob::~ProcessesWatchJob() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool ProcessesWatchJob::refresh(const WatchSort sort, const std::size_t top) {
    {
        const std::scoped_lock lock{mutex_};
        if (busy_) {
            return false;
        }
        busy_ = true;
    }
    // The previous refresh's thread has finished (busy_ was false), so joining it does not wait.
    if (thread_.joinable()) {
        thread_.join();
    }
    thread_ = std::thread{[this, sort, top]() { work(sort, top); }};
    return true;
}

bool ProcessesWatchJob::busy() const {
    const std::scoped_lock lock{mutex_};
    return busy_;
}

WatchView ProcessesWatchJob::view() const {
    const std::scoped_lock lock{mutex_};
    return view_;
}

void ProcessesWatchJob::work(const WatchSort sort, const std::size_t top) {
    if (!accounts_read_) {
        // /etc/passwd itself rather than getpwent(), which other threads of the window may be using: accounts of
        // other NSS sources (LDAP, SSSD) are then shown by number.
        const Expected<std::string> passwd{platform::read_kernel_text(roots_.path("/etc/passwd"), kMaxPasswdBytes)};
        if (passwd.has_value()) {
            accounts_ = platform::parse_passwd(passwd.value());
        }
        accounts_read_ = true;
    }
    std::unique_ptr<Snapshot> now{std::make_unique<Snapshot>(take_snapshot(roots_, watch_snapshot_options()))};
    const bool sampled{previous_ != nullptr};
    WatchSample sample{};
    if (sampled) {
        WatchOptions options{};
        options.sort = sort;
        options.top = top;
        options.accounts = accounts_;
        sample = watch_sample(*previous_, *now, platform::clock_ticks_per_second().value_or(kDefaultTicks),
                              read_loadavg(roots_), core::wall_now(), options);
    }
    previous_ = std::move(now);
    const std::scoped_lock lock{mutex_};
    if (sampled) {
        view_.history.add(sample);
        view_.sample = std::move(sample);
        ++view_.refreshes;
    }
    busy_ = false;
}

}  // namespace house::processes
