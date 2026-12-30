#include "gui/remote_hosts.hpp"

#include <sys/types.h>

#include <cstdint>
#include <utility>

#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "gui/settings_store.hpp"
#include "platform/environment.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

/// Writes one window asks for in its life: far beyond any session, the bound of the worker's loop.
constexpr std::uint64_t kMaxRounds{100000000U};
/// ssh gives up on a host that does not answer after this many seconds.
constexpr const char* kConnectTimeout{"ConnectTimeout=20"};
/// The hello can come late: the connection, then sudo, then the engine's start-up.
constexpr std::uint32_t kHelloSeconds{60U};

}  // namespace

std::string remote_label(const RemoteHost& host) {
    return fill(host.administrator ? tr("{0} via ssh and sudo") : tr("{0} via ssh"), {host.destination});
}

ProcessCommand ssh_command(const RemoteHost& host, const std::string& ssh_program) {
    ProcessCommand command{};
    // `--` ends ssh's options, so the destination is never read as one (destination_problem refuses a dash too).
    // The remote command is fixed words: nothing the person typed reaches the remote shell.
    command.arguments = {ssh_program, "-T",
                         "-o",        "BatchMode=yes",
                         "-o",        kConnectTimeout,
                         "-o",        "ServerAliveInterval=15",
                         "-o",        "ServerAliveCountMax=4",
                         "-o",        "ClearAllForwardings=yes",
                         "--",        host.destination};
    if (host.administrator) {
        command.arguments.emplace_back("sudo");
        command.arguments.emplace_back("-n");
    }
    command.arguments.emplace_back("housewerk");
    command.arguments.emplace_back("serve");
    command.arguments.emplace_back("--stdio");
    const platform::Variables mine{platform::process_variables()};
    for (const char* const name :
         {"HOME", "USER", "LOGNAME", "PATH", "LANG", "SSH_AUTH_SOCK", "XDG_RUNTIME_DIR", "KRB5CCNAME"}) {
        const auto found{mine.find(name)};
        if (found != mine.end()) {
            command.environment.insert(*found);
        }
    }
    command.label = remote_label(host);
    command.hello_seconds = kHelloSeconds;
    command.failure =
        host.administrator
            ? fill(tr("Housewerk could not start on {0} as administrator. The window signs in only with an ssh key or "
                      "ssh-agent, to a server already in known_hosts (connect once with ssh in a terminal); "
                      "Housewerk must be installed there, and sudo must allow it without a password."),
                   {host.destination})
            : fill(tr("Housewerk could not start on {0}. The window signs in only with an ssh key or ssh-agent, to a "
                      "server already in known_hosts (connect once with ssh in a terminal); Housewerk must be "
                      "installed there."),
                   {host.destination});
    return command;
}

RecentHostsFile::RecentHostsFile(Locate locate) : locate_{std::move(locate)} {
    worker_ = std::thread{[this]() { work(); }};
}

RecentHostsFile::~RecentHostsFile() {
    {
        const std::scoped_lock lock{mutex_};
        stopping_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void RecentHostsFile::save(std::vector<RemoteHost> hosts) {
    {
        const std::scoped_lock lock{mutex_};
        to_save_ = std::move(hosts);
        save_pending_ = true;
    }
    wake_.notify_all();
}

std::vector<HostsEvent> RecentHostsFile::poll() {
    std::vector<HostsEvent> taken{};
    const std::scoped_lock lock{mutex_};
    taken.swap(events_);
    return taken;
}

void RecentHostsFile::emit(HostsEvent event) {
    const std::scoped_lock lock{mutex_};
    events_.push_back(std::move(event));
}

void RecentHostsFile::work() {
    std::string path{};
    std::string error{};
    if (!locate_(path, error)) {
        HostsEvent failed{};
        failed.error = std::move(error);
        emit(std::move(failed));
        path.clear();
    } else {
        HostsEvent loaded{};
        loaded.loaded = true;
        if (!takt::is_ok(core::read_hosts(path, loaded.hosts))) {
            loaded.error = fill(tr("The list of servers ({0}) cannot be read."), {path});
        }
        emit(std::move(loaded));
    }
    for (std::uint64_t round{0U}; round < kMaxRounds; ++round) {
        std::vector<RemoteHost> hosts{};
        bool stop{false};
        {
            std::unique_lock<std::mutex> lock{mutex_};
            wake_.wait(lock, [this]() { return stopping_ || save_pending_; });
            stop = stopping_ && !save_pending_;
            hosts = std::move(to_save_);
            save_pending_ = false;
        }
        if (stop) {
            break;
        }
        // Without a path (it could not be located) the list lives only in this window, as said when it opened.
        if (!path.empty() && !takt::is_ok(core::write_hosts(path, hosts))) {
            HostsEvent failed{};
            failed.error = fill(tr("The list of servers ({0}) cannot be written."), {path});
            emit(std::move(failed));
        }
    }
}

bool locate_user_hosts_file(std::string& path, std::string& error) {
    StoreSetup setup{};
    if (!open_user_locations(setup, error)) {
        return false;
    }
    path = setup.locations.config_dir + "/" + std::string{core::kServersFileName};
    return true;
}

}  // namespace house::gui
