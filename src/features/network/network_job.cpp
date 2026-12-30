#include "features/network/network_job.hpp"

#include <utility>

#include "platform/proc.hpp"

namespace house::network {

namespace {

/// /etc/passwd of a large site.
constexpr std::size_t kMaxPasswdBytes{std::size_t{16U} << 20U};

}  // namespace

NetworkJob::NetworkJob(JobSources sources, const std::uint32_t uid, const bool root)
    : sources_{std::move(sources)}, uid_{uid}, root_{root} {}

NetworkJob::~NetworkJob() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool NetworkJob::refresh(const bool all) {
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
    thread_ = std::thread{[this, all]() { work(all); }};
    return true;
}

bool NetworkJob::busy() const {
    const std::scoped_lock lock{mutex_};
    return busy_;
}

JobView NetworkJob::view() const {
    const std::scoped_lock lock{mutex_};
    return view_;
}

void NetworkJob::work(const bool all) {
    if (!accounts_read_) {
        // /etc/passwd itself rather than getpwent(), which other threads of the window may be using: accounts of
        // other NSS sources (LDAP, SSSD) are then shown by number.
        const Expected<std::string> passwd{
            platform::read_kernel_text(sources_.roots.path("/etc/passwd"), kMaxPasswdBytes)};
        if (passwd.has_value()) {
            accounts_ = platform::parse_passwd(passwd.value());
        }
        accounts_read_ = true;
    }
    SnapshotOptions options{};
    options.sockets = sources_.sockets;
    std::unique_ptr<Snapshot> now{std::make_unique<Snapshot>(take_snapshot(sources_.roots, options))};
    const Expected<std::vector<platform::LoginRecord>> logins{sources_.logins ? sources_.logins()
                                                                              : platform::read_logins(sources_.roots)};
    ReportOptions report_options{};
    report_options.all = all;
    report_options.root = root_;
    report_options.uid = uid_;
    report_options.accounts = accounts_;
    Report report{build_report(previous_.get(), *now, logins, report_options)};
    previous_ = std::move(now);
    const std::scoped_lock lock{mutex_};
    view_.report = std::move(report);
    ++view_.refreshes;
    busy_ = false;
}

}  // namespace house::network
