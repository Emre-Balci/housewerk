// The window's engine on another machine: the destination check, the ssh command, the servers' list and its file.
// ssh itself is a /bin/sh script in the test's own temporary folder, so nothing connects anywhere and nothing is
// deleted outside that folder.

#include <sys/stat.h>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/store/atomic_file.hpp"
#include "gui/process_backend.hpp"
#include "gui/remote_hosts.hpp"
#include "takt/time/clock.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::gui::Event;
using house::gui::EventKind;
using house::gui::HostsEvent;
using house::gui::ProcessBackend;
using house::gui::RecentHostsFile;
using house::gui::RemoteHost;

namespace {

/// A stand-in for ssh: it finds the destination after `--`, refuses any remote command but the server's, fails for a
/// destination starting with "fail" (as ssh does when it cannot sign in, exit 255), and otherwise answers as a server
/// whose host is the destination, root when started through `sudo -n`.
constexpr const char* kFakeSsh{R"SH(#!/bin/sh
dest=""
while [ $# -gt 0 ]; do
  if [ "$1" = "--" ]; then shift; dest=$1; shift; break; fi
  shift
done
case "$*" in
  "housewerk serve --stdio") uid=1000 ;;
  "sudo -n housewerk serve --stdio") uid=0 ;;
  *) exit 254 ;;
esac
case "$dest" in fail*) exit 255 ;; esac
printf '{"type":"hello","protocol":1,"version":"0.0.0","uid":%s,"host":"%s"}\n' "$uid" "$dest"
while read -r line; do
  id=$(printf '%s' "$line" | sed 's/^{"id":\([0-9]*\).*/\1/')
  printf '{"id":%s,"result":{}}\n' "$id"
  case "$line" in *'"method":"shutdown"'*) exit 0 ;; esac
done
)SH"};

/// Ignores SIGPIPE while alive, as the window does from start-up.
class IgnoreSigpipe final {
public:
    IgnoreSigpipe() noexcept : previous_{std::signal(SIGPIPE, SIG_IGN)} {}
    ~IgnoreSigpipe() {
        static_cast<void>(std::signal(SIGPIPE, previous_));
    }
    IgnoreSigpipe(const IgnoreSigpipe&) = delete;
    IgnoreSigpipe& operator=(const IgnoreSigpipe&) = delete;
    IgnoreSigpipe(IgnoreSigpipe&&) = delete;
    IgnoreSigpipe& operator=(IgnoreSigpipe&&) = delete;

private:
    void (*previous_)(int);
};

/// Writes the fake ssh into @p folder. @return its path.
[[nodiscard]] std::string write_fake_ssh(const test::TempDirectory& folder) {
    const std::string path{folder.entry("ssh")};
    CHECK(house::core::write_file_atomically(path, kFakeSsh, 0700) == takt::Status::kOk);
    return path;
}

/// Waits (at most 20 s) for the first kReady or kError of @p backend.
[[nodiscard]] Event first_answer(ProcessBackend& backend) {
    const takt::TimePoint deadline{takt::MonotonicClock::now() + std::chrono::seconds{20}};
    while (takt::MonotonicClock::now() < deadline) {
        for (Event& event : backend.poll()) {
            if ((event.kind == EventKind::kReady) || (event.kind == EventKind::kError)) {
                return std::move(event);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    CHECK(false);
    return Event{};
}

/// Waits (at most 20 s) for the next event of @p file.
[[nodiscard]] HostsEvent next_event(RecentHostsFile& file) {
    const takt::TimePoint deadline{takt::MonotonicClock::now() + std::chrono::seconds{20}};
    while (takt::MonotonicClock::now() < deadline) {
        std::vector<HostsEvent> events{file.poll()};
        if (!events.empty()) {
            return std::move(events.front());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    CHECK(false);
    return HostsEvent{};
}

}  // namespace

TEST_CASE(remote_destination_problems) {
    using house::gui::destination_problem;
    CHECK(destination_problem("server1").empty());
    CHECK(destination_problem("admin@server1.example.org").empty());
    CHECK(destination_problem("ssh://admin@server1:2222").empty());
    CHECK(destination_problem("admin@[fe80::1%eth0]").empty());
    CHECK(destination_problem("my_alias-2").empty());
    CHECK(!destination_problem("").empty());
    CHECK(!destination_problem("-oProxyCommand=touch /tmp/x").empty());
    CHECK(!destination_problem("-p").empty());
    CHECK(!destination_problem("server1 rm").empty());
    CHECK(!destination_problem("server1;rm").empty());
    CHECK(!destination_problem("server1$(id)").empty());
    CHECK(!destination_problem("a'b").empty());
    CHECK(!destination_problem("a\nb").empty());
    CHECK(!destination_problem(std::string(house::gui::kMaxDestination + 1U, 'a')).empty());
    CHECK(destination_problem(std::string(house::gui::kMaxDestination, 'a')).empty());
}

TEST_CASE(remote_ssh_command) {
    const house::gui::ProcessCommand plain{house::gui::ssh_command(RemoteHost{"admin@server1", false}, "/x/ssh")};
    REQUIRE(plain.arguments.size() >= 5U);
    CHECK(plain.arguments.front() == "/x/ssh");
    CHECK(plain.label == "admin@server1 via ssh");
    CHECK(plain.failure.find("admin@server1") != std::string::npos);
    CHECK(plain.failure.find("known_hosts") != std::string::npos);
    const std::vector<std::string> tail{plain.arguments.end() - 5, plain.arguments.end()};
    CHECK(tail == (std::vector<std::string>{"--", "admin@server1", "housewerk", "serve", "--stdio"}));
    bool batch{false};
    bool no_terminal{false};
    for (const std::string& argument : plain.arguments) {
        batch = batch || (argument == "BatchMode=yes");
        no_terminal = no_terminal || (argument == "-T");
    }
    CHECK(batch);
    CHECK(no_terminal);
    // Only what ssh needs of the environment goes to it.
    for (const auto& variable : plain.environment) {
        CHECK((variable.first == "HOME") || (variable.first == "USER") || (variable.first == "LOGNAME") ||
              (variable.first == "PATH") || (variable.first == "LANG") || (variable.first == "SSH_AUTH_SOCK") ||
              (variable.first == "XDG_RUNTIME_DIR") || (variable.first == "KRB5CCNAME"));
    }

    const house::gui::ProcessCommand root{house::gui::ssh_command(RemoteHost{"server1", true}, "/x/ssh")};
    const std::vector<std::string> root_tail{root.arguments.end() - 7, root.arguments.end()};
    CHECK(root_tail == (std::vector<std::string>{"--", "server1", "sudo", "-n", "housewerk", "serve", "--stdio"}));
    CHECK(root.label == "server1 via ssh and sudo");
    CHECK(root.failure.find("sudo") != std::string::npos);
}

TEST_CASE(remote_recent_hosts_list) {
    std::vector<RemoteHost> recent{};
    house::gui::remember_host(recent, RemoteHost{"a", false});
    house::gui::remember_host(recent, RemoteHost{"b", false});
    house::gui::remember_host(recent, RemoteHost{"a", true});
    house::gui::remember_host(recent, RemoteHost{"b", false});
    REQUIRE(recent.size() == 3U);
    CHECK(recent[0] == (RemoteHost{"b", false}));
    CHECK(recent[1] == (RemoteHost{"a", true}));
    CHECK(recent[2] == (RemoteHost{"a", false}));
    for (std::size_t index{0U}; index < 20U; ++index) {
        house::gui::remember_host(recent, RemoteHost{"h" + std::to_string(index), false});
    }
    CHECK(recent.size() == house::gui::kMaxRecentHosts);
    CHECK(recent.front().destination == "h19");

    const std::vector<RemoteHost> some{{"admin@server1", true}, {"ssh://b:2222", false}};
    CHECK(house::gui::parse_hosts(house::gui::format_hosts(some)) == some);
    // Comments, blank lines, unknown words, bad names and repeats are skipped.
    const std::vector<RemoteHost> parsed{house::gui::parse_hosts(
        "# list\n\n  ssh   server1  \r\nsudo -oProxyCommand=x\nscp server2\nssh a b\nssh server1\nsudo server1\nssh")};
    CHECK(parsed == (std::vector<RemoteHost>{{"server1", false}, {"server1", true}}));
}

TEST_CASE(remote_hosts_file_round_trip) {
    const test::TempDirectory folder;
    REQUIRE(folder.valid());
    const std::string path{folder.entry("config/housewerk/servers.txt")};
    const auto locate{[path](std::string& where, std::string&) {
        where = path;
        return true;
    }};
    {
        RecentHostsFile file{locate};
        const HostsEvent opened{next_event(file)};
        CHECK(opened.loaded);
        CHECK(opened.hosts.empty());
        CHECK(opened.error.empty());
        file.save({{"old", false}});
        file.save({{"server1", true}, {"server2", false}});
    }  // the last write is finished before the worker stops
    struct stat info{};
    REQUIRE(::stat(path.c_str(), &info) == 0);
    CHECK((info.st_mode & 0777U) == 0600U);
    {
        RecentHostsFile file{locate};
        const HostsEvent opened{next_event(file)};
        CHECK(opened.loaded);
        CHECK(opened.hosts == (std::vector<RemoteHost>{{"server1", true}, {"server2", false}}));
    }
    {
        RecentHostsFile file{[](std::string&, std::string& error) {
            error = "no home";
            return false;
        }};
        const HostsEvent failed{next_event(file)};
        CHECK(!failed.loaded);
        CHECK(failed.error == "no home");
        file.save({{"server1", false}});  // kept only in the window: nothing to write to
    }
}

TEST_CASE(remote_backend_through_ssh) {
    const IgnoreSigpipe ignore{};
    const test::TempDirectory folder;
    REQUIRE(folder.valid());
    const std::string ssh{write_fake_ssh(folder)};
    {
        ProcessBackend backend{house::gui::ssh_command(RemoteHost{"admin@server1", false}, ssh)};
        const Event ready{first_answer(backend)};
        CHECK(ready.kind == EventKind::kReady);
        CHECK(ready.info.host == "admin@server1");
        CHECK(ready.info.uid == 1000U);
        CHECK(ready.info.label == "admin@server1 via ssh");
    }
    {
        ProcessBackend backend{house::gui::ssh_command(RemoteHost{"server1", true}, ssh)};
        const Event ready{first_answer(backend)};
        CHECK(ready.kind == EventKind::kReady);
        CHECK(ready.info.root);
    }
    {
        // ssh cannot sign in: the window says how to set it up.
        ProcessBackend backend{house::gui::ssh_command(RemoteHost{"failhost", false}, ssh)};
        const Event failed{first_answer(backend)};
        CHECK(failed.kind == EventKind::kError);
        CHECK(failed.request == 0U);
        CHECK(failed.message.find("failhost") != std::string::npos);
        CHECK(failed.message.find("known_hosts") != std::string::npos);
    }
}
