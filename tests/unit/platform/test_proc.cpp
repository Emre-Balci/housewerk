#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "platform/expected.hpp"
#include "platform/proc.hpp"
#include "platform/system_roots.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using house::Expected;
using house::platform::SystemRoots;
using takt::Status;

[[nodiscard]] bool make_folders(const std::string& path) {
    bool ok{true};
    for (std::size_t index{1U}; ok && (index <= path.size()); ++index) {
        if ((index == path.size()) || (path[index] == '/')) {
            const std::string part{path.substr(0U, index)};
            ok = (::mkdir(part.c_str(), 0700) == 0) || (::access(part.c_str(), F_OK) == 0);
        }
    }
    return ok;
}

[[nodiscard]] bool write_text(const std::string& path, const std::string_view text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    if (ok) {
        ok = (std::fwrite(text.data(), 1U, text.size(), stream) == text.size());
        ok = (std::fclose(stream) == 0) && ok;
    }
    return ok;
}

/// Writes @p text to @p relative below the fixture root, making the folders.
[[nodiscard]] bool put(const test::TempDirectory& root, const std::string& relative, const std::string_view text) {
    const std::string path{root.path() + relative};
    return make_folders(path.substr(0U, path.rfind('/'))) && write_text(path, text);
}

constexpr const char* kStatLine{
    "42 (bash) S 1 42 42 34816 42 4194560 1000 2000 3 4 150 250 5 6 20 0 3 0 9000 123456789 1500 "
    "18446744073709551615 1 1 0 0 0 0 0 0 0 0 0 0 17 2 0 0 0 0 0\n"};

[[nodiscard]] std::int32_t this_pid() {
    return ::getpid();
}

[[nodiscard]] bool ends_with(const std::string& text, const std::string_view suffix) {
    return (text.size() >= suffix.size()) && (text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0);
}

}  // namespace

TEST_CASE(stat_parses_the_fields) {
    const Expected<house::platform::ProcessStat> parsed{house::platform::parse_process_stat(kStatLine)};
    REQUIRE(parsed.has_value());
    const house::platform::ProcessStat& stat{parsed.value()};
    CHECK(stat.pid == 42);
    CHECK(stat.comm == "bash");
    CHECK(stat.state == 'S');
    CHECK(stat.ppid == 1);
    CHECK(stat.pgrp == 42);
    CHECK(stat.session == 42);
    CHECK(stat.tty_nr == 34816);
    CHECK(stat.utime_ticks == 150U);
    CHECK(stat.stime_ticks == 250U);
    CHECK(stat.num_threads == 3U);
    CHECK(stat.start_time_ticks == 9000U);
    CHECK(stat.vsize_bytes == 123456789U);
    CHECK(stat.rss_pages == 1500U);
}

TEST_CASE(stat_comm_may_hold_spaces_and_parentheses) {
    const std::string line{"7 ((a) b) R 1 7 7 0 -1 0 0 0 0 0 1 2 0 0 20 0 1 0 5 100 10 0\n"};
    const Expected<house::platform::ProcessStat> parsed{house::platform::parse_process_stat(line)};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().comm == "(a) b");
    CHECK(parsed.value().state == 'R');
    CHECK(parsed.value().ppid == 1);
    CHECK(parsed.value().rss_pages == 10U);
}

TEST_CASE(stat_rejects_truncated_and_malformed_text) {
    CHECK(house::platform::parse_process_stat("").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_process_stat("42 (bash").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_process_stat(")(").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_process_stat("42 (bash) S 1 42 42 34816").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_process_stat("x (bash) S 1 42 42 34816 42 4194560 1000 2000 3 4 150 250 5 6 20 0 "
                                              "3 0 9000 1 1")
              .status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_process_stat("42 (bash) SS 1 42 42 34816 42 4194560 1000 2000 3 4 150 250 5 6 20 "
                                              "0 3 0 9000 1 1")
              .status() == Status::kInvalidArgument);
    const std::string cut{kStatLine};
    for (std::size_t length{0U}; length < cut.size(); length += 7U) {
        // Any prefix must be handled without a crash; the answer does not matter.
        CHECK(house::platform::parse_process_stat(std::string_view{cut}.substr(0U, length)).status() !=
              Status::kNotFound);
    }
}

TEST_CASE(status_parses_and_converts_kilobytes) {
    const std::string text{
        "Name:\tfirefox\nUmask:\t0022\nState:\tS (sleeping)\nTracerPid:\t77\nUid:\t1000\t1001\t1000\t1000\n"
        "VmRSS:\t   2048 kB\nRssAnon:\t 1024 kB\nRssFile:\t 512 kB\nRssShmem:\t 8 kB\nVmSwap:\t 4 kB\nThreads:\t12\n"};
    const Expected<house::platform::ProcessStatus> parsed{house::platform::parse_process_status(text)};
    REQUIRE(parsed.has_value());
    const house::platform::ProcessStatus& status{parsed.value()};
    CHECK(status.name == "firefox");
    CHECK(status.real_uid == 1000U);
    CHECK(status.effective_uid == 1001U);
    CHECK(status.vm_rss_bytes == 2048UL * 1024UL);
    CHECK(status.rss_anon_bytes == 1024UL * 1024UL);
    CHECK(status.rss_file_bytes == 512UL * 1024UL);
    CHECK(status.rss_shmem_bytes == 8UL * 1024UL);
    CHECK(status.vm_swap_bytes == 4UL * 1024UL);
    CHECK(status.threads == 12U);
    CHECK(status.tracer_pid == 77);
}

TEST_CASE(status_without_rssanon_is_an_old_kernel) {
    const std::string text{"Name:\tcat\nUid:\t0\t0\t0\t0\nVmRSS:\t100 kB\nThreads:\t1\n"};
    const Expected<house::platform::ProcessStatus> parsed{house::platform::parse_process_status(text)};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().vm_rss_bytes == 102400U);
    CHECK(parsed.value().rss_anon_bytes == 0U);
    CHECK(parsed.value().rss_file_bytes == 0U);
    CHECK(parsed.value().vm_swap_bytes == 0U);
}

TEST_CASE(status_of_a_kernel_thread_has_no_memory_lines) {
    const Expected<house::platform::ProcessStatus> parsed{
        house::platform::parse_process_status("Name:\tkthreadd\nUid:\t0\t0\t0\t0\nThreads:\t1\n")};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().vm_rss_bytes == 0U);
}

TEST_CASE(status_rejects_malformed_text) {
    CHECK(house::platform::parse_process_status("").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_process_status("Uid:\t0\t0\n").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_process_status("Name:\tx\nVmRSS:\tlots kB\n").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_process_status("Name:\tx\nVmRSS:\t99999999999999999999 kB\n").status() ==
          Status::kInvalidArgument);
    CHECK(house::platform::parse_process_status("Name:\tx\nUid:\t5\n").status() == Status::kInvalidArgument);
}

TEST_CASE(io_parses_the_four_counters) {
    const std::string text{
        "rchar: 100\nwchar: 200\nsyscr: 3\nsyscw: 4\nread_bytes: 4096\nwrite_bytes: 8192\ncancelled_write_bytes: 0\n"};
    const takt::Result<house::platform::ProcessIo> parsed{house::platform::parse_process_io(text)};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().rchar == 100U);
    CHECK(parsed.value().wchar == 200U);
    CHECK(parsed.value().read_bytes == 4096U);
    CHECK(parsed.value().write_bytes == 8192U);
    CHECK(house::platform::parse_process_io("rchar: 1\n").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_process_io("").status() == Status::kInvalidArgument);
}

TEST_CASE(meminfo_converts_to_bytes) {
    const std::string text{
        "MemTotal:       16000 kB\nMemFree:         1000 kB\nMemAvailable:    9000 kB\nBuffers:          100 kB\n"
        "Cached:          2000 kB\nSwapTotal:       4000 kB\nSwapFree:        3000 kB\nDirty:             10 kB\n"
        "Shmem:            300 kB\nSReclaimable:     400 kB\nHugePages_Total:       0\nCommitLimit:    12000 kB\n"
        "Committed_AS:    7000 kB\n"};
    const takt::Result<house::platform::MemInfo> parsed{house::platform::parse_meminfo(text)};
    REQUIRE(parsed.has_value());
    const house::platform::MemInfo& info{parsed.value()};
    CHECK(info.total == 16000UL * 1024UL);
    CHECK(info.free == 1000UL * 1024UL);
    CHECK(info.available == 9000UL * 1024UL);
    CHECK(info.has_available);
    CHECK(info.buffers == 100UL * 1024UL);
    CHECK(info.cached == 2000UL * 1024UL);
    CHECK(info.swap_total == 4000UL * 1024UL);
    CHECK(info.swap_free == 3000UL * 1024UL);
    CHECK(info.dirty == 10UL * 1024UL);
    CHECK(info.shmem == 300UL * 1024UL);
    CHECK(info.sreclaimable == 400UL * 1024UL);
    CHECK(info.committed_as == 7000UL * 1024UL);
    CHECK(info.commit_limit == 12000UL * 1024UL);
}

TEST_CASE(meminfo_without_memavailable_is_an_old_kernel) {
    const takt::Result<house::platform::MemInfo> parsed{
        house::platform::parse_meminfo("MemTotal: 100 kB\nMemFree: 40 kB\nCached: 10 kB\n")};
    REQUIRE(parsed.has_value());
    CHECK(!parsed.value().has_available);
    CHECK(parsed.value().available == 0U);
    CHECK(parsed.value().free == 40UL * 1024UL);
    CHECK(house::platform::parse_meminfo("").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_meminfo("MemFree: 40 kB\n").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_meminfo("MemTotal: many kB\n").status() == Status::kInvalidArgument);
}

TEST_CASE(pressure_with_and_without_the_full_line) {
    const takt::Result<house::platform::Pressure> both{house::platform::parse_pressure(
        "some avg10=1.25 avg60=0.50 avg300=12.00 total=123456\nfull avg10=0.00 avg60=0.07 avg300=100.00 total=99\n")};
    REQUIRE(both.has_value());
    CHECK(both.value().some_avg10 == 125U);
    CHECK(both.value().some_avg60 == 50U);
    CHECK(both.value().some_avg300 == 1200U);
    CHECK(both.value().some_total_us == 123456U);
    CHECK(both.value().has_full);
    CHECK(both.value().full_avg10 == 0U);
    CHECK(both.value().full_avg60 == 7U);
    CHECK(both.value().full_avg300 == 10000U);
    CHECK(both.value().full_total_us == 99U);

    const takt::Result<house::platform::Pressure> some_only{
        house::platform::parse_pressure("some avg10=0.01 avg60=0.02 avg300=0.03 total=5\n")};
    REQUIRE(some_only.has_value());
    CHECK(!some_only.value().has_full);
    CHECK(some_only.value().some_avg300 == 3U);

    CHECK(house::platform::parse_pressure("").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_pressure("some avg10=1.0 avg60=0 avg300=0\n").status() == Status::kInvalidArgument);
    CHECK(house::platform::parse_pressure("some avg10=x avg60=0 avg300=0 total=1\n").status() ==
          Status::kInvalidArgument);
    CHECK(house::platform::parse_pressure("full avg10=0 avg60=0 avg300=0 total=1\n").status() ==
          Status::kInvalidArgument);
}

TEST_CASE(cgroup_path_of_v2_hybrid_and_v1_systems) {
    const Expected<std::string> v2{house::platform::parse_cgroup_path("0::/user.slice/user-1000.slice\n")};
    REQUIRE(v2.has_value());
    CHECK(v2.value() == "/user.slice/user-1000.slice");

    const Expected<std::string> hybrid{
        house::platform::parse_cgroup_path("12:cpu,cpuacct:/user.slice\n11:memory:/user.slice\n1:name=systemd:/"
                                           "user.slice\n0::/system.slice/ssh.service\n")};
    REQUIRE(hybrid.has_value());
    CHECK(hybrid.value() == "/system.slice/ssh.service");

    CHECK(house::platform::parse_cgroup_path("12:cpu,cpuacct:/a\n1:name=systemd:/a\n").status() == Status::kNotFound);
    CHECK(house::platform::parse_cgroup_path("").status() == Status::kNotFound);
    CHECK(house::platform::parse_cgroup_path("0::\n").status() == Status::kInvalidArgument);
}

TEST_CASE(unit_cgroup_path_of_v2_and_v1_systems) {
    using house::platform::parse_unit_cgroup_path;
    const Expected<std::string> v2{parse_unit_cgroup_path("0::/system.slice/nginx.service\n")};
    REQUIRE(v2.has_value());
    CHECK(v2.value() == "/system.slice/nginx.service");
    // Hybrid: the unified line wins.
    const Expected<std::string> hybrid{
        parse_unit_cgroup_path("1:name=systemd:/user.slice\n0::/system.slice/ssh.service\n")};
    REQUIRE(hybrid.has_value());
    CHECK(hybrid.value() == "/system.slice/ssh.service");
    // cgroup v1 only (RHEL 7 and 8): systemd's named hierarchy.
    const Expected<std::string> v1{
        parse_unit_cgroup_path("12:cpu,cpuacct:/system.slice\n1:name=systemd:/system.slice/crond.service\n")};
    REQUIRE(v1.has_value());
    CHECK(v1.value() == "/system.slice/crond.service");
    CHECK(parse_unit_cgroup_path("12:cpu,cpuacct:/a\n").status() == Status::kNotFound);
    CHECK(parse_unit_cgroup_path("1:name=systemd:\n").status() == Status::kInvalidArgument);
    CHECK(parse_unit_cgroup_path("").status() == Status::kNotFound);
}

TEST_CASE(deleted_mappings_of_maps) {
    const std::string maps{
        "55d0c0a00000-55d0c0a21000 r--p 00000000 08:01 131 /usr/sbin/nginx (deleted)\n"
        "55d0c0a21000-55d0c0b00000 r-xp 00021000 08:01 131 /usr/sbin/nginx (deleted)\n"
        "7f0000000000-7f0000100000 r--p 00000000 08:01 200 /usr/lib/x86_64-linux-gnu/libssl.so.3 (deleted)\n"
        "7f0000100000-7f0000200000 r-xp 00100000 08:01 200 /usr/lib/x86_64-linux-gnu/libssl.so.3 (deleted)\n"
        "7f0000200000-7f0000300000 r--p 00000000 08:01 300 /usr/lib/locale/locale-archive\n"
        "7f0000300000-7f0000400000 rw-s 00000000 00:01 400 /memfd:wayland-shm (deleted)\n"
        "7f0000400000-7f0000500000 rw-s 00000000 00:05 500 /dev/shm/cache file (deleted)\n"
        "7f0000500000-7f0000600000 rw-p 00000000 00:00 0 \n"
        "7ffd00000000-7ffd00021000 rw-p 00000000 00:00 0                          [stack]\n"
        "garbage\n"};
    const std::vector<house::platform::DeletedMapping> files{house::platform::parse_deleted_mappings(maps, 10U)};
    REQUIRE(files.size() == 4U);
    CHECK(files[0].path == "/usr/sbin/nginx");
    CHECK(files[0].executable);
    CHECK(files[1].path == "/usr/lib/x86_64-linux-gnu/libssl.so.3");
    CHECK(files[1].executable);
    CHECK(files[2].path == "/memfd:wayland-shm");
    CHECK(!files[2].executable);
    CHECK(files[3].path == "/dev/shm/cache file");
    CHECK(house::platform::parse_deleted_mappings(maps, 1U).size() == 1U);
    CHECK(house::platform::parse_deleted_mappings("", 10U).empty());
}

TEST_CASE(cmdline_and_environ_split_on_nul) {
    const std::string cmdline{"/bin/sh\0-c\0\0echo\0", 17U};
    const std::vector<std::string> arguments{house::platform::parse_cmdline(cmdline)};
    CHECK(arguments == (std::vector<std::string>{"/bin/sh", "-c", "", "echo"}));
    CHECK(house::platform::parse_cmdline("").empty());
    CHECK(house::platform::parse_cmdline(std::string_view{"a\0b", 3U}).size() == 2U);

    const std::string block{"HOME=/root\0PATH=/bin:/usr/bin\0=bad\0noequals\0EMPTY=\0", 51U};
    const house::platform::Variables variables{house::platform::parse_environ(block)};
    CHECK(variables.size() == 3U);
    CHECK(variables.at("HOME") == "/root");
    CHECK(variables.at("PATH") == "/bin:/usr/bin");
    CHECK(variables.at("EMPTY").empty());
}

TEST_CASE(exe_link_strips_deleted) {
    const Expected<house::platform::ProcessExe> plain{house::platform::parse_exe_link("/usr/bin/vim")};
    REQUIRE(plain.has_value());
    CHECK(plain.value().path == "/usr/bin/vim");
    CHECK(!plain.value().deleted);
    const Expected<house::platform::ProcessExe> gone{house::platform::parse_exe_link("/usr/bin/vim (deleted)")};
    REQUIRE(gone.has_value());
    CHECK(gone.value().path == "/usr/bin/vim");
    CHECK(gone.value().deleted);
    CHECK(house::platform::parse_exe_link("").status() == Status::kInvalidArgument);
}

TEST_CASE(fixture_tree_is_read_through_the_roots) {
    const test::TempDirectory folder;
    REQUIRE(folder.valid());
    REQUIRE(put(folder, "/proc/42/stat", kStatLine));
    REQUIRE(put(folder, "/proc/42/status", "Name:\tbash\nUid:\t1000\t1000\t1000\t1000\nThreads:\t3\n"));
    REQUIRE(put(folder, "/proc/42/io", "rchar: 1\nwchar: 2\nread_bytes: 3\nwrite_bytes: 4\n"));
    REQUIRE(put(folder, "/proc/42/cmdline", std::string_view{"bash\0-l\0", 8U}));
    REQUIRE(put(folder, "/proc/42/environ", std::string_view{"A=1\0B=2\0", 8U}));
    REQUIRE(put(folder, "/proc/42/cgroup", "0::/user.slice\n"));
    REQUIRE(put(folder, "/proc/42/fd/0", ""));
    REQUIRE(put(folder, "/proc/42/fd/1", ""));
    REQUIRE(put(folder, "/proc/42/fd/2", ""));
    REQUIRE(put(folder, "/proc/7/stat", kStatLine));
    REQUIRE(put(folder, "/proc/self_not_a_pid/x", ""));
    REQUIRE(put(folder, "/proc/meminfo", "MemTotal: 8 kB\n"));
    REQUIRE(put(folder, "/proc/pressure/memory", "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\n"));
    REQUIRE(put(folder, "/sys/fs/cgroup/user.slice/memory.current", "max\n"));
    REQUIRE(put(folder, "/sys/fs/cgroup/user.slice/pids.max", "4096\n"));
    REQUIRE(put(folder, "/sys/fs/cgroup/user.slice/bad", "lots\n"));
    REQUIRE(::symlink("/usr/bin/vim (deleted)", (folder.path() + "/proc/42/exe").c_str()) == 0);
    const SystemRoots roots{folder.path()};

    const Expected<std::vector<std::int32_t>> pids{house::platform::list_processes(roots)};
    REQUIRE(pids.has_value());
    CHECK(pids.value() == (std::vector<std::int32_t>{7, 42}));

    REQUIRE(house::platform::read_process_stat(roots, 42).has_value());
    CHECK(house::platform::read_process_stat(roots, 43).status() == Status::kNotFound);
    CHECK(house::platform::read_process_status(roots, 42).value().name == "bash");
    CHECK(house::platform::read_process_io(roots, 42).value().write_bytes == 4U);
    CHECK(house::platform::read_process_io(roots, 7).status() == Status::kNotFound);
    CHECK(house::platform::count_open_files(roots, 42, 100U).value_or(0U) == 3U);
    CHECK(house::platform::count_open_files(roots, 42, 2U).value_or(0U) == 2U);
    CHECK(house::platform::count_open_files(roots, 7, 2U).status() == Status::kNotFound);

    const Expected<house::platform::ProcessExe> exe{house::platform::read_exe(roots, 42)};
    REQUIRE(exe.has_value());
    CHECK(exe.value().path == "/usr/bin/vim");
    CHECK(exe.value().deleted);
    CHECK(house::platform::read_exe(roots, 7).status() == Status::kNotFound);

    const Expected<std::vector<std::string>> cmdline{house::platform::read_cmdline(roots, 42)};
    REQUIRE(cmdline.has_value());
    CHECK(cmdline.value() == (std::vector<std::string>{"bash", "-l"}));
    const Expected<house::platform::Variables> environment{house::platform::read_environ(roots, 42)};
    REQUIRE(environment.has_value());
    CHECK(environment.value().at("B") == "2");

    CHECK(house::platform::read_meminfo(roots).value().total == 8192U);
    CHECK(house::platform::read_pressure(roots, "memory").has_value());
    CHECK(house::platform::read_pressure(roots, "io").status() == Status::kNotFound);
    CHECK(house::platform::read_pressure(roots, "../x").status() == Status::kInvalidArgument);
    CHECK(house::platform::read_cgroup_path(roots, 42).value() == "/user.slice");
    CHECK(house::platform::read_cgroup_path(roots, 7).status() == Status::kNotFound);

    const takt::Result<std::uint64_t> current{
        house::platform::read_cgroup_value(roots, "/user.slice", "memory.current")};
    REQUIRE(current.has_value());
    CHECK(current.value() == std::numeric_limits<std::uint64_t>::max());
    CHECK(house::platform::read_cgroup_value(roots, "/user.slice", "pids.max").value_or(0U) == 4096U);
    CHECK(house::platform::read_cgroup_value(roots, "/user.slice", "bad").status() == Status::kInvalidArgument);
    CHECK(house::platform::read_cgroup_value(roots, "/nothing", "pids.max").status() == Status::kNotFound);
    CHECK(house::platform::read_cgroup_value(roots, "user.slice", "pids.max").status() == Status::kInvalidArgument);
    CHECK(house::platform::read_cgroup_value(roots, "/user.slice/../x", "pids.max").status() ==
          Status::kInvalidArgument);
    CHECK(house::platform::read_cgroup_value(roots, "/user.slice", "../pids.max").status() == Status::kInvalidArgument);
}

TEST_CASE(missing_proc_is_not_found) {
    const test::TempDirectory folder;
    REQUIRE(folder.valid());
    const SystemRoots roots{folder.path()};
    CHECK(house::platform::list_processes(roots).status() == Status::kNotFound);
    CHECK(house::platform::read_meminfo(roots).status() == Status::kNotFound);
}

TEST_CASE(this_process_is_visible_in_the_live_proc) {
    const SystemRoots roots{};
    const std::int32_t pid{this_pid()};

    const Expected<std::vector<std::int32_t>> pids{house::platform::list_processes(roots)};
    REQUIRE(pids.has_value());
    CHECK(std::find(pids.value().begin(), pids.value().end(), pid) != pids.value().end());
    CHECK(std::is_sorted(pids.value().begin(), pids.value().end()));

    const Expected<house::platform::ProcessStat> stat{house::platform::read_process_stat(roots, pid)};
    REQUIRE(stat.has_value());
    CHECK(stat.value().pid == pid);
    CHECK((stat.value().state == 'R' || stat.value().state == 'S'));
    CHECK(stat.value().comm == std::string{"house_platform_tests"}.substr(0U, 15U));
    CHECK(stat.value().ppid == ::getppid());
    CHECK(stat.value().num_threads >= 1U);
    CHECK(stat.value().rss_pages > 0U);

    const Expected<house::platform::ProcessStatus> status{house::platform::read_process_status(roots, pid)};
    REQUIRE(status.has_value());
    CHECK(status.value().real_uid == ::getuid());
    CHECK(status.value().vm_rss_bytes > 0U);

    const Expected<house::platform::ProcessExe> exe{house::platform::read_exe(roots, pid)};
    REQUIRE(exe.has_value());
    CHECK(ends_with(exe.value().path, "house_platform_tests"));
    CHECK(!exe.value().deleted);

    const Expected<std::vector<std::string>> cmdline{house::platform::read_cmdline(roots, pid)};
    REQUIRE(cmdline.has_value());
    REQUIRE(!cmdline.value().empty());
    CHECK(ends_with(cmdline.value().front(), "house_platform_tests"));

    CHECK(house::platform::read_environ(roots, pid).has_value());
    CHECK(house::platform::count_open_files(roots, pid, 100000U).value_or(0U) >= 3U);

    const takt::Result<house::platform::ProcessIo> io{house::platform::read_process_io(roots, pid)};
    CHECK((io.has_value() || io.status() == Status::kNotFound || io.status() == Status::kPermissionDenied));

    const Expected<std::string> cgroup{house::platform::read_cgroup_path(roots, pid)};
    CHECK((cgroup.has_value() || cgroup.status() == Status::kNotFound));
}

TEST_CASE(live_system_facts) {
    const SystemRoots roots{};
    const takt::Result<house::platform::MemInfo> memory{house::platform::read_meminfo(roots)};
    REQUIRE(memory.has_value());
    CHECK(memory.value().total > 0U);
    CHECK(memory.value().free <= memory.value().total);
    const takt::Result<house::platform::Pressure> pressure{house::platform::read_pressure(roots, "memory")};
    CHECK((pressure.has_value() || pressure.status() == Status::kNotFound ||
           pressure.status() == Status::kPermissionDenied));
    CHECK(house::platform::clock_ticks_per_second().value_or(0U) >= 1U);
    CHECK(house::platform::page_size().value_or(0U) >= 4096U);
}
