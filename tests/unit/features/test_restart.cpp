// check-restart: the rules as pure functions, then a whole check over a fixture tree (/proc, the kernel module
// folders, /run and /etc/passwd in the test's own temporary folder). It only reads.

#include <sys/stat.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "features/restart/restart.hpp"
#include "features/restart/restart_format.hpp"
#include "features/restart/restart_job.hpp"
#include "takt/time/clock.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::restart::Kind;
using house::restart::Place;
using house::restart::ProcessFacts;
using house::restart::Restart;

namespace {

[[nodiscard]] bool make_folders(const std::string& path) {
    bool ok{true};
    for (std::size_t slash{path.find('/', 1U)}; ok && (slash != std::string::npos);
         slash = path.find('/', slash + 1U)) {
        const std::string part{path.substr(0U, slash)};
        ok = (::mkdir(part.c_str(), 0700) == 0) || (errno == EEXIST);
    }
    return ok && ((::mkdir(path.c_str(), 0700) == 0) || (errno == EEXIST));
}

[[nodiscard]] bool put(const test::TempDirectory& root, const std::string& relative, const std::string& text) {
    const std::string path{root.path() + relative};
    if (!make_folders(path.substr(0U, path.rfind('/')))) {
        return false;
    }
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    if (ok) {
        ok = (std::fwrite(text.data(), 1U, text.size(), stream) == text.size());
        ok = (std::fclose(stream) == 0) && ok;
    }
    return ok;
}

[[nodiscard]] bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

[[nodiscard]] ProcessFacts facts(const std::int32_t pid, const std::uint32_t uid, const std::string& name,
                                 const std::string& cgroup, const std::vector<std::string>& files) {
    ProcessFacts process{};
    process.pid = pid;
    process.uid = uid;
    process.name = name;
    process.cgroup = cgroup;
    process.files = files;
    return process;
}

/// A process of the fixture: status, cgroup and maps (one deleted library when @p library is not empty).
[[nodiscard]] bool put_process(const test::TempDirectory& root, const std::int32_t pid, const std::string& name,
                               const std::uint32_t uid, const std::string& cgroup, const std::string& library) {
    const std::string base{"/proc/" + std::to_string(pid)};
    const std::string id{std::to_string(uid)};
    std::string maps{"55d000000000-55d000021000 r-xp 00000000 08:01 11 /usr/bin/" + name + "\n"};
    if (!library.empty()) {
        maps += "7f0000100000-7f0000200000 r-xp 00100000 08:01 200 " + library + " (deleted)\n";
    }
    return put(root, base + "/status", "Name:\t" + name + "\nUid:\t" + id + "\t" + id + "\t" + id + "\t" + id + "\n") &&
           put(root, base + "/cgroup", "0::" + cgroup + "\n") && put(root, base + "/maps", maps) &&
           put(root, base + "/cmdline", std::string{name} + std::string(1U, '\0'));
}

}  // namespace

TEST_CASE(restart_place_of_cgroup_paths) {
    using house::restart::place_of;
    const Place nginx{place_of("/system.slice/nginx.service")};
    CHECK(nginx.kind == Kind::kSystemService);
    CHECK(nginx.unit == "nginx.service");
    CHECK(place_of("/system.slice/system-getty.slice/getty@tty1.service").unit == "getty@tty1.service");
    // A delegated subtree of a service is still that service.
    CHECK(place_of("/system.slice/containerd.service/sub/cgroup").unit == "containerd.service");
    CHECK(place_of("/init.scope").kind == Kind::kSystemManager);
    const Place session{place_of("/user.slice/user-1000.slice/session-3.scope")};
    CHECK(session.kind == Kind::kSession);
    CHECK(session.session == "3");
    const Place pipewire{place_of("/user.slice/user-1000.slice/user@1000.service/session.slice/pipewire.service")};
    CHECK(pipewire.kind == Kind::kUserService);
    CHECK(pipewire.unit == "pipewire.service");
    CHECK(place_of("/user.slice/user-1000.slice/user@1000.service/init.scope").kind == Kind::kUserManager);
    CHECK(place_of("/user.slice/user-1000.slice/user@1000.service").kind == Kind::kUserManager);
    const Place app{place_of("/user.slice/user-1000.slice/user@1000.service/app.slice/app-firefox-12.scope")};
    CHECK(app.kind == Kind::kProgram);
    CHECK(app.unit == "app-firefox-12.scope");
    CHECK(place_of("/system.slice/docker-1a2b3c.scope").kind == Kind::kContainer);
    CHECK(place_of("/kubepods.slice/kubepods-pod1.slice/cri-containerd-9f.scope").kind == Kind::kContainer);
    CHECK(place_of("").kind == Kind::kProgram);
    CHECK(place_of("/").unit.empty());
    // A name a user made in a delegated subtree is not a unit: no command is built from it.
    const Place crafted{place_of("/user.slice/user-1000.slice/user@1000.service/x;rm -rf ~.service")};
    CHECK(crafted.kind == Kind::kProgram);
    CHECK(crafted.unit.empty());
}

TEST_CASE(restart_unit_names_and_system_code) {
    using house::restart::is_unit_name;
    CHECK(is_unit_name("nginx.service"));
    CHECK(is_unit_name("getty@tty1.service"));
    CHECK(is_unit_name("systemd-fsck@dev-disk-by\\x2duuid-1.service"));
    CHECK(!is_unit_name(".service"));
    CHECK(!is_unit_name("nginx"));
    CHECK(!is_unit_name("a b.service"));
    CHECK(!is_unit_name("a$(id).service"));
    CHECK(!is_unit_name(std::string(300U, 'a') + ".service"));

    using house::restart::is_system_code;
    CHECK(is_system_code({"/usr/lib/x86_64-linux-gnu/libssl.so.3", false}));
    CHECK(is_system_code({"/usr/sbin/nginx", true}));
    CHECK(is_system_code({"/opt/app/lib/libapp.so", false}));
    CHECK(!is_system_code({"/usr/lib/locale/locale-archive", false}));
    CHECK(!is_system_code({"/memfd:wayland-shm", false}));
    CHECK(!is_system_code({"/dev/shm/x.so", true}));
    CHECK(!is_system_code({"/home/bob/.cache/lib.so", true}));
    CHECK(!is_system_code({"/tmp/a.so", true}));
}

TEST_CASE(restart_versions_and_reboot) {
    using house::restart::compare_versions;
    CHECK(compare_versions("6.8.0-49-generic", "6.8.0-9-generic") > 0);
    CHECK(compare_versions("6.8.0-9-generic", "6.8.0-49-generic") < 0);
    CHECK(compare_versions("4.18.0-553.el8_10.x86_64", "4.18.0-513.el8_9.x86_64") > 0);
    CHECK(compare_versions("6.10.1", "6.9.12") > 0);
    CHECK(compare_versions("6.1.0", "6.1.0") == 0);
    CHECK(compare_versions("6.1.0-1", "6.1.0") > 0);
    CHECK(compare_versions("6.01", "6.1") == 0);

    using house::restart::kernel_flavour;
    CHECK(kernel_flavour("6.8.0-49-generic") == "generic");
    CHECK(kernel_flavour("6.1.0-27-amd64") == "amd64");
    CHECK(kernel_flavour("4.18.0-553.el8_10.x86_64").empty());
    CHECK(kernel_flavour("6.12.4-arch1-1").empty());

    using house::restart::decide_reboot;
    const auto newer{decide_reboot("6.8.0-45-generic", {"6.8.0-45-generic", "6.8.0-49-generic", "6.8.0-50-lowlatency"},
                                   "", false, {})};
    CHECK(newer.kernel_checked);
    CHECK(newer.newer_kernel);
    CHECK(newer.newest == "6.8.0-49-generic");  // the other flavour is not compared
    CHECK(!newer.running_removed);
    CHECK(newer.needed());

    const auto current{decide_reboot("6.8.0-49-generic", {"6.8.0-45-generic", "6.8.0-49-generic"}, "", false, {})};
    CHECK(!current.needed());

    // Arch removes the running kernel's modules on upgrade.
    const auto removed{decide_reboot("6.12.4-arch1-1", {"6.12.6-arch1-1"}, "", false, {})};
    CHECK(removed.running_removed);
    CHECK(removed.newer_kernel);
    CHECK(removed.needed());

    const auto container{decide_reboot("6.8.0-45-generic", {"6.8.0-49-generic"}, "docker", false, {})};
    CHECK(!container.kernel_checked);
    CHECK(!container.needed());
    CHECK(contains(house::restart::reboot_text(container), "container (docker)"));
    CHECK(contains(house::restart::reboot_text(decide_reboot("6.6.87.2-microsoft-standard-WSL2", {}, "wsl", false, {})),
                   "WSL"));

    const auto flagged{decide_reboot("6.8.0-49-generic", {}, "", true, {"libc6"})};
    CHECK(!flagged.kernel_checked);
    CHECK(flagged.needed());
    CHECK(contains(house::restart::reboot_text(flagged), "libc6"));
}

TEST_CASE(restart_grouping_and_commands) {
    const std::map<std::uint32_t, std::string> users{{0U, "root"}, {1000U, "bob"}};
    const std::string ssl{"/usr/lib/libssl.so.3"};
    const std::vector<ProcessFacts> processes{
        facts(812, 0U, "nginx", "/system.slice/nginx.service", {ssl}),
        facts(813, 33U, "nginx", "/system.slice/nginx.service", {ssl, "/usr/sbin/nginx"}),
        facts(1, 0U, "systemd", "/init.scope", {"/usr/lib/libc.so.6"}),
        facts(500, 0U, "dbus-daemon", "/system.slice/dbus.service", {ssl}),
        facts(1300, 1000U, "pipewire", "/user.slice/user-1000.slice/user@1000.service/session.slice/pipewire.service",
              {ssl}),
        facts(1200, 1000U, "bash", "/user.slice/user-1000.slice/session-3.scope", {"/usr/lib/libc.so.6"}),
        facts(1201, 1000U, "vim", "/user.slice/user-1000.slice/session-3.scope", {"/usr/lib/libc.so.6"}),
        facts(1400, 1000U, "firefox", "", {ssl}),
        facts(1500, 0U, "app", "/system.slice/docker-1a2b.scope", {ssl}),
    };
    const std::vector<Restart> restarts{house::restart::group_restarts(processes, users)};
    REQUIRE(restarts.size() == 7U);
    CHECK(restarts[0].kind == Kind::kSystemManager);
    CHECK(restarts[0].command == "systemctl daemon-reexec");
    CHECK(restarts[1].unit == "dbus.service");
    CHECK(restarts[1].caution);
    CHECK(restarts[2].unit == "nginx.service");
    CHECK(restarts[2].command == "systemctl restart nginx.service");
    CHECK(!restarts[2].caution);
    CHECK(restarts[2].pids == (std::vector<std::int32_t>{812, 813}));
    CHECK(restarts[2].names == (std::vector<std::string>{"nginx"}));
    CHECK(restarts[2].files == (std::vector<std::string>{ssl, "/usr/sbin/nginx"}));
    CHECK(restarts[3].kind == Kind::kUserService);
    CHECK(restarts[3].command == "systemctl --user restart pipewire.service");
    CHECK(restarts[3].user == "bob");
    CHECK(contains(house::restart::advice_text(restarts[3]), "As bob"));
    CHECK(restarts[4].kind == Kind::kSession);
    CHECK(restarts[4].pids.size() == 2U);
    CHECK(restarts[4].command.empty());
    CHECK(house::restart::title_text(restarts[4]) == "session 3 of bob");
    CHECK(restarts[5].kind == Kind::kContainer);
    CHECK(restarts[6].kind == Kind::kProgram);
    CHECK(restarts[6].command.empty());
    CHECK(house::restart::title_text(restarts[6]) == "firefox of bob");

    // Many files: the list is cut, the rest counted.
    std::vector<std::string> many{};
    for (std::size_t index{0U}; index < 20U; ++index) {
        many.push_back("/usr/lib/lib" + std::to_string(index) + ".so");
    }
    const std::vector<Restart> cut{
        house::restart::group_restarts({facts(9, 0U, "big", "/system.slice/big.service", many)}, users)};
    REQUIRE(cut.size() == 1U);
    CHECK(cut[0].files.size() == house::restart::kMaxFilesShown);
    CHECK(cut[0].more_files == 4U);
}

TEST_CASE(restart_output_and_nagios) {
    house::restart::Report report{};
    report.root = true;
    report.reboot = house::restart::decide_reboot("6.8.0-49-generic", {"6.8.0-49-generic"}, "", false, {});
    const house::restart::NagiosReport ok{house::restart::nagios_report(report)};
    CHECK(ok.state == house::restart::NagiosState::kOk);
    CHECK(ok.line ==
          "RESTART OK - nothing to restart | services=0;;;0 user_services=0;;;0 sessions=0;;;0 programs=0;;;0 "
          "reboot=0;;;0;1");
    CHECK(contains(house::restart::render_text(report), "No reboot needed"));

    report.restarts = house::restart::group_restarts(
        {facts(812, 0U, "nginx", "/system.slice/nginx.service", {"/usr/lib/libssl.so.3"}),
         facts(1200, 1000U, "bash", "/user.slice/user-1000.slice/session-3.scope", {"/usr/lib/libc.so.6"})},
        {});
    report.reboot =
        house::restart::decide_reboot("6.8.0-45-generic", {"6.8.0-45-generic", "6.8.0-49-generic"}, "", false, {});
    const house::restart::NagiosReport warning{house::restart::nagios_report(report)};
    CHECK(warning.state == house::restart::NagiosState::kWarning);
    CHECK(warning.line ==
          "RESTART WARNING - reboot needed (kernel 6.8.0-49-generic installed, 6.8.0-45-generic runs); 1 service, "
          "1 session to restart | services=1;;;0 user_services=0;;;0 sessions=1;;;0 programs=0;;;0 reboot=1;;;0;1");

    const std::string text{house::restart::render_text(report)};
    CHECK(contains(text, "Reboot needed: kernel 6.8.0-49-generic is installed, 6.8.0-45-generic runs."));
    CHECK(contains(text, "Services to restart:"));
    CHECK(contains(text, "Run: systemctl restart nginx.service"));
    CHECK(contains(text, "Sessions to log out of and back in:"));
    CHECK(contains(text, "/usr/lib/libssl.so.3"));

    const std::string json{house::restart::render_json(report)};
    CHECK(contains(json, "\"schema\": 1"));
    CHECK(contains(json, "\"kind\": \"system-service\""));
    CHECK(contains(json, "\"command\": \"systemctl restart nginx.service\""));
    CHECK(contains(json, "\"newer_kernel\": true"));

    report.root = false;
    report.unreadable = 12U;
    CHECK(house::restart::nagios_report(report).state == house::restart::NagiosState::kUnknown);
    CHECK(contains(house::restart::render_text(report), "12 processes of other users could not be read"));
    report.restarts.clear();
    CHECK(contains(house::restart::render_text(report), "None of the processes that could be read"));
    report.root = true;
    CHECK(contains(house::restart::render_text(report), "no service or program needs a restart"));
}

TEST_CASE(restart_check_reads_a_fixture_tree) {
    const test::TempDirectory folder;
    REQUIRE(folder.valid());
    REQUIRE(put_process(folder, 100, "nginx", 0U, "/system.slice/nginx.service", "/usr/lib/libssl.so.3"));
    REQUIRE(put_process(folder, 101, "nginx", 33U, "/system.slice/nginx.service", "/usr/lib/libssl.so.3"));
    REQUIRE(put_process(folder, 200, "bash", 1000U, "/user.slice/user-1000.slice/session-3.scope", ""));
    REQUIRE(put_process(folder, 300, "housewerk", 1000U, "/user.slice/user-1000.slice/session-3.scope",
                        "/usr/lib/libc.so.6"));  // the check itself: skipped
    REQUIRE(put(folder, "/proc/sys/kernel/osrelease", "6.8.0-45-generic\n"));
    REQUIRE(make_folders(folder.path() + "/usr/lib/modules/6.8.0-45-generic"));
    REQUIRE(make_folders(folder.path() + "/usr/lib/modules/6.8.0-49-generic"));
    REQUIRE(put(folder, "/run/reboot-required", ""));
    REQUIRE(put(folder, "/run/reboot-required.pkgs", "linux-image-6.8.0-49-generic\nlibc6\nlibc6\n"));
    REQUIRE(put(folder, "/etc/passwd", "root:x:0:0::/root:/bin/sh\nbob:x:1000:1000::/home/bob:/bin/sh\n"));

    const house::restart::Report report{house::restart::check(house::platform::SystemRoots{folder.path()}, true, 300)};
    CHECK(report.processes == 3U);
    REQUIRE(report.restarts.size() == 1U);
    CHECK(report.restarts[0].unit == "nginx.service");
    CHECK(report.restarts[0].pids == (std::vector<std::int32_t>{100, 101}));
    CHECK(report.reboot.kernel_checked);
    CHECK(report.reboot.newer_kernel);
    CHECK(report.reboot.flagged);
    CHECK(report.reboot.flagged_by == (std::vector<std::string>{"linux-image-6.8.0-49-generic", "libc6"}));
    CHECK(report.anything());

    // In a container the kernels are not compared.
    REQUIRE(put(folder, "/.dockerenv", ""));
    const house::restart::Report inside{house::restart::check(house::platform::SystemRoots{folder.path()}, true, 300)};
    CHECK(inside.reboot.container == "docker");
    CHECK(!inside.reboot.newer_kernel);
}

TEST_CASE(restart_job_runs_the_check) {
    const test::TempDirectory folder;
    REQUIRE(folder.valid());
    REQUIRE(put_process(folder, 100, "nginx", 0U, "/system.slice/nginx.service", "/usr/lib/libssl.so.3"));
    house::restart::RestartJob job{house::platform::SystemRoots{folder.path()}, true, 1};
    REQUIRE(job.start());
    const takt::TimePoint deadline{takt::MonotonicClock::now() + std::chrono::seconds{20}};
    while (job.busy() && (takt::MonotonicClock::now() < deadline)) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    const house::restart::JobView view{job.view()};
    CHECK(view.checks == 1U);
    REQUIRE(view.report.restarts.size() == 1U);
    CHECK(view.report.restarts[0].unit == "nginx.service");
}
