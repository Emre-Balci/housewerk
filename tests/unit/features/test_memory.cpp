// Memory status and freeing up, against a fixture tree of /proc and /sys in the test's own folder: the kernel's
// control files written here are plain files of that folder, never the real ones.

#include <sys/stat.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "features/memory/memory.hpp"
#include "features/memory/memory_format.hpp"
#include "features/memory/memory_job.hpp"
#include "platform/kernel_files.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace memory = house::memory;
namespace platform = house::platform;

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

[[nodiscard]] std::string read(const test::TempDirectory& root, const std::string& relative) {
    std::string text{};
    std::FILE* const stream{std::fopen((root.path() + relative).c_str(), "r")};
    if (stream != nullptr) {
        std::array<char, 256U> buffer{};
        const std::size_t count{std::fread(buffer.data(), 1U, buffer.size(), stream)};
        text.assign(buffer.data(), count);
        static_cast<void>(std::fclose(stream));
    }
    return text;
}

constexpr const char* kMeminfo{
    "MemTotal:       16000000 kB\n"
    "MemFree:         2000000 kB\n"
    "MemAvailable:   10000000 kB\n"
    "Buffers:          100000 kB\n"
    "Cached:          6000000 kB\n"
    "SwapTotal:       4000000 kB\n"
    "SwapFree:        3000000 kB\n"
    "Dirty:              1200 kB\n"
    "Shmem:            400000 kB\n"
    "Committed_AS:   12000000 kB\n"
    "CommitLimit:    12000000 kB\n"
    "Zswap:             50000 kB\n"
    "Zswapped:         200000 kB\n"};

[[nodiscard]] std::string status_file(const std::string& name, const std::uint32_t uid, const std::uint64_t rss_kb) {
    return "Name:\t" + name + "\nUid:\t" + std::to_string(uid) + "\t" + std::to_string(uid) + "\t" +
           std::to_string(uid) + "\t" + std::to_string(uid) + "\nVmRSS:\t" + std::to_string(rss_kb) +
           " kB\nRssAnon:\t" + std::to_string(rss_kb / 2U) + " kB\nVmSwap:\t10 kB\nThreads:\t1\n";
}

/// A system of three processes, PSI, one zram device and zswap.
[[nodiscard]] bool make_system(const test::TempDirectory& root) {
    return put(root, "/proc/meminfo", kMeminfo) &&
           put(root, "/proc/pressure/memory",
               "some avg10=6.50 avg60=1.00 avg300=0.10 total=1000\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n") &&
           put(root, "/proc/10/status", status_file("small", 1000U, 1000U)) &&
           put(root, "/proc/20/status", status_file("big", 1000U, 900000U)) &&
           put(root, "/proc/20/smaps_rollup", "Rss:  900000 kB\nPss:  800000 kB\nPss_Anon: 1 kB\n") &&
           put(root, "/proc/30/status", status_file("kthread", 0U, 0U)) &&
           put(root, "/sys/block/zram0/disksize", "4294967296\n") &&
           put(root, "/sys/block/zram0/mm_stat", "1000000 250000 260000 0 260000 0 0 0 0\n") &&
           put(root, "/sys/block/zram1/disksize", "0\n") && put(root, "/sys/block/sda/size", "1\n") &&
           put(root, "/sys/module/zswap/parameters/enabled", "Y\n");
}

constexpr const char* kUserCgroup{"/sys/fs/cgroup/user.slice/user-1000.slice/user@1000.service"};

/// The kernel's control files, as empty files the test may write.
[[nodiscard]] bool make_controls(const test::TempDirectory& root) {
    return put(root, std::string{kUserCgroup} + "/memory.reclaim", "") &&
           put(root, std::string{kUserCgroup} + "/memory.stat",
               "anon 100\nfile 200\ninactive_anon 4096\ninactive_file 8192\nbogus line\n") &&
           put(root, "/proc/sys/vm/drop_caches", "") && put(root, "/proc/sys/vm/compact_memory", "");
}

}  // namespace

TEST_CASE(kernel_files_parse_zram_pss_and_flat_keyed_files) {
    platform::ZramDevice device{};
    CHECK(platform::parse_zram_mm_stat("100 20 30 0 0", device));
    CHECK(device.original_bytes == 100U);
    CHECK(device.compressed_bytes == 20U);
    CHECK(device.memory_used == 30U);
    CHECK(!platform::parse_zram_mm_stat("100 x", device));

    CHECK(platform::parse_pss("Rss: 10 kB\nPss_Anon: 3 kB\nPss: 7 kB\n").value_or(0U) == std::uint64_t{7U} * 1024U);
    CHECK(platform::parse_pss("Rss: 10 kB\n").status() == takt::Status::kNotFound);

    const auto values{platform::parse_flat_keyed("anon 5\nfile 7\nnot-a-number x\n\n")};
    REQUIRE(values.size() == 2U);
    CHECK(values[1].first == "file");
    CHECK(values[1].second == 7U);
}

TEST_CASE(kernel_control_writes_only_the_memory_control_files) {
    const test::TempDirectory folder{};
    const platform::SystemRoots roots{folder.path()};
    REQUIRE(make_controls(folder));
    REQUIRE(put(folder, "/etc/passwd", "root:x:0:0::/root:/bin/sh\n"));
    using takt::Status;
    CHECK(platform::write_kernel_control(roots, "/etc/passwd", "1") == Status::kInvalidArgument);
    CHECK(platform::write_kernel_control(roots, "/proc/sys/vm/swappiness", "1") == Status::kInvalidArgument);
    CHECK(platform::write_kernel_control(roots, "/sys/fs/cgroup/../../etc/memory.reclaim", "1") ==
          Status::kInvalidArgument);
    CHECK(platform::write_kernel_control(roots, "/sys/fs/cgroup//memory.reclaim", "1") == Status::kInvalidArgument);
    CHECK(platform::write_kernel_control(roots, "/proc/sys/vm/drop_caches", "1\n3") == Status::kInvalidArgument);
    CHECK(platform::write_kernel_control(roots, "/proc/sys/vm/drop_caches", "") == Status::kInvalidArgument);
    // A control file the kernel does not have is not created.
    CHECK(platform::write_kernel_control(roots, "/sys/fs/cgroup/other/memory.reclaim", "1") == Status::kNotFound);
    CHECK(read(folder, "/etc/passwd") == "root:x:0:0::/root:/bin/sh\n");

    CHECK(platform::write_kernel_control(roots, "/proc/sys/vm/drop_caches", "3") == Status::kOk);
    CHECK(read(folder, "/proc/sys/vm/drop_caches") == "3");
    CHECK(platform::write_kernel_control(roots, std::string{kUserCgroup} + "/memory.reclaim", "1G") == Status::kOk);
    CHECK(platform::can_write_kernel_control(roots, "/proc/sys/vm/compact_memory"));
    CHECK(!platform::can_write_kernel_control(roots, "/etc/passwd"));
}

TEST_CASE(status_reads_memory_pressure_zram_zswap_and_the_biggest_processes) {
    const test::TempDirectory folder{};
    REQUIRE(make_system(folder));
    memory::StatusOptions options{};
    options.top = 1U;
    const memory::MemoryStatus status{memory::read_status(platform::SystemRoots{folder.path()}, options)};
    REQUIRE(status.has_info);
    CHECK(status.info.has_zswap);
    CHECK(status.info.zswapped == std::uint64_t{200000U} * 1024U);
    CHECK(memory::available_bytes(status.info) == std::uint64_t{10000000U} * 1024U);
    CHECK(memory::used_bytes(status.info) == std::uint64_t{6000000U} * 1024U);
    REQUIRE(status.has_pressure);
    CHECK(memory::pressure_word(status.pressure) == "moderate");
    REQUIRE(status.zram.size() == 1U);  // zram1 has no disk size: not in use
    CHECK(status.zram[0].name == "zram0");
    CHECK(memory::zram_line(status.zram[0]).find("(4.0x)") != std::string::npos);
    CHECK(status.zswap.present);
    CHECK(status.zswap.enabled);
    CHECK(status.processes == 2U);  // the kernel thread has no memory of its own
    REQUIRE(status.top.size() == 1U);
    CHECK(status.top[0].name == "big");
    CHECK(status.top[0].has_pss);
    CHECK(status.top[0].pss == std::uint64_t{800000U} * 1024U);

    const std::string text{memory::render_status_text(status)};
    CHECK(text.find("Pressure: moderate") != std::string::npos);
    CHECK(text.find("zswap: on") != std::string::npos);
    const std::string json{memory::render_status_json(status)};
    CHECK(json.find("\"level\": \"moderate\"") != std::string::npos);
    CHECK(json.find("\"name\": \"big\"") != std::string::npos);
}

TEST_CASE(pressure_words_and_the_top_processes) {
    platform::Pressure pressure{};
    CHECK(memory::pressure_word(pressure) == "none");
    pressure.some_avg10 = 10U;
    CHECK(memory::pressure_word(pressure) == "light");
    pressure.some_avg10 = 2500U;
    CHECK(memory::pressure_word(pressure) == "heavy");

    std::vector<memory::ProcessMemory> processes(3U);
    processes[0].pid = 3;
    processes[0].rss = 5U;
    processes[1].pid = 1;
    processes[1].rss = 9U;
    processes[2].pid = 2;
    processes[2].rss = 9U;
    memory::keep_top(processes, 2U);
    REQUIRE(processes.size() == 2U);
    CHECK(processes[0].pid == 1);
    CHECK(processes[1].pid == 2);

    platform::MemInfo old_kernel{};
    old_kernel.total = 100U;
    old_kernel.free = 10U;
    old_kernel.buffers = 5U;
    old_kernel.cached = 20U;
    CHECK(memory::available_bytes(old_kernel) == 35U);
    CHECK(memory::used_bytes(old_kernel) == 65U);
}

TEST_CASE(actions_follow_what_the_process_may_write) {
    const test::TempDirectory folder{};
    const platform::SystemRoots roots{folder.path()};
    const memory::FreeContext nothing{memory::detect_context(roots, 1000U, false)};
    CHECK(nothing.reclaim_cgroup == "/user.slice/user-1000.slice/user@1000.service");
    CHECK(!nothing.can_reclaim);
    CHECK(!nothing.can_drop_caches);
    const std::vector<memory::ActionInfo> none{memory::list_actions(nothing)};
    REQUIRE(none.size() == memory::kFreeActionCount);
    CHECK(!none[0].available);
    CHECK(none[1].why_not.find("sudo housewerk free-memory --drop-caches") != std::string::npos);

    REQUIRE(make_controls(folder));
    const memory::FreeContext user{memory::detect_context(roots, 1000U, false)};
    CHECK(user.can_reclaim);
    const std::vector<memory::ActionInfo> actions{memory::list_actions(user)};
    CHECK(actions[0].ticked_by_default);
    // The cache drops and compaction are never ticked by default, as DiskCleaner's standby list.
    CHECK(!actions[1].ticked_by_default);
    CHECK(!actions[2].ticked_by_default);
    CHECK(!actions[3].ticked_by_default);

    memory::FreeAction action{memory::FreeAction::kReclaim};
    CHECK(memory::action_from_name("slab", action));
    CHECK(action == memory::FreeAction::kDropSlab);
    CHECK(!memory::action_from_name("everything", action));
}

TEST_CASE(free_up_writes_the_controls_once_each_and_syncs_once) {
    const test::TempDirectory folder{};
    const platform::SystemRoots roots{folder.path()};
    REQUIRE(make_system(folder));
    REQUIRE(make_controls(folder));
    const memory::FreeContext context{memory::detect_context(roots, 1000U, false)};
    int syncs{0};
    memory::FreeHooks hooks{};
    hooks.sync = [&syncs]() { ++syncs; };
    const std::vector<memory::FreeAction> all{memory::FreeAction::kCompact, memory::FreeAction::kDropSlab,
                                              memory::FreeAction::kDropPageCache, memory::FreeAction::kReclaim,
                                              memory::FreeAction::kReclaim};
    const memory::FreeResult result{memory::free_up(roots, context, all, hooks)};
    CHECK(result.all_ok());
    REQUIRE(result.actions.size() == 4U);
    CHECK(result.actions[0].action == memory::FreeAction::kReclaim);
    CHECK(syncs == 1);
    // With swap, the user's own session gives back its idle cache and its idle program memory.
    CHECK(read(folder, std::string{kUserCgroup} + "/memory.reclaim") == std::to_string(8192U + 4096U));
    CHECK(read(folder, "/proc/sys/vm/drop_caches") == "2");  // "1", then "2" written over it
    CHECK(read(folder, "/proc/sys/vm/compact_memory") == "1");
    CHECK(result.has_before);
    CHECK(result.available_before == std::uint64_t{10000000U} * 1024U);
    CHECK(memory::render_free_text(result).find("Available memory:") != std::string::npos);
    CHECK(memory::render_free_json(result).find("\"action\": \"compact\"") != std::string::npos);
}

TEST_CASE(free_up_refuses_what_is_not_available_without_trying) {
    const test::TempDirectory folder{};
    const platform::SystemRoots roots{folder.path()};
    REQUIRE(make_system(folder));
    REQUIRE(make_controls(folder));
    memory::FreeContext context{memory::detect_context(roots, 1000U, false)};
    context.can_drop_caches = false;
    int syncs{0};
    memory::FreeHooks hooks{};
    hooks.sync = [&syncs]() { ++syncs; };
    const memory::FreeResult result{memory::free_up(roots, context, {memory::FreeAction::kDropPageCache}, hooks)};
    REQUIRE(result.actions.size() == 1U);
    CHECK(result.actions[0].status == takt::Status::kPermissionDenied);
    CHECK(!result.all_ok());
    CHECK(syncs == 0);
    CHECK(read(folder, "/proc/sys/vm/drop_caches").empty());

    // As root, system-wide reclaim leaves idle program memory alone: only the inactive file cache is asked for.
    REQUIRE(put(folder, "/sys/fs/cgroup/memory.reclaim", ""));
    REQUIRE(put(folder, "/sys/fs/cgroup/memory.stat", "inactive_anon 4096\ninactive_file 8192\n"));
    const memory::FreeContext root{memory::detect_context(roots, 0U, true)};
    CHECK(root.reclaim_cgroup == "/");
    const memory::FreeResult reclaimed{memory::free_up(roots, root, {memory::FreeAction::kReclaim}, hooks)};
    CHECK(reclaimed.all_ok());
    CHECK(read(folder, "/sys/fs/cgroup/memory.reclaim") == "8192");
}

TEST_CASE(memory_job_reads_and_frees_off_the_callers_thread) {
    const test::TempDirectory folder{};
    REQUIRE(make_system(folder));
    REQUIRE(make_controls(folder));
    memory::FreeHooks hooks{};
    hooks.sync = []() {};
    memory::MemoryJob job{platform::SystemRoots{folder.path()}, 1000U, false, hooks};
    const auto wait{[&job]() {
        // At most 10 s: each action reads a few small files.
        for (int round{0}; (round < 1000) && job.busy(); ++round) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        CHECK(!job.busy());
        return job.view();
    }};
    REQUIRE(job.refresh(5U));
    memory::JobView view{wait()};
    CHECK(view.refreshes == 1U);
    CHECK(view.status.top.size() == 2U);
    CHECK(view.context.can_reclaim);
    REQUIRE(job.free({memory::FreeAction::kReclaim}, 5U));
    view = wait();
    CHECK(view.frees == 1U);
    CHECK(view.refreshes == 2U);
    CHECK(view.freed.all_ok());
}
