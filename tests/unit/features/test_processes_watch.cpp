// Live processes: the load average, the sort, a sample of two made-up snapshots (machine CPU and memory, per-process
// CPU and disk, the counts, the busiest by each sort), the history, the three renderings, and the window's job on
// the real /proc (it only reads).

#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "core/columns.hpp"
#include "features/processes/processes_format.hpp"
#include "features/processes/processes_watch.hpp"
#include "features/processes/processes_watch_job.hpp"
#include "test_framework.hpp"

namespace processes = house::processes;
namespace platform = house::platform;

namespace {

constexpr std::int64_t kSecond{1000000000};
constexpr std::uint64_t kTicks{100U};
constexpr std::uint64_t kMiB{std::uint64_t{1024U} * 1024U};

[[nodiscard]] processes::ProcessFacts facts_of(const std::int32_t pid, const std::string& comm, const std::uint32_t uid,
                                               const char state, const std::uint64_t cpu_ticks, const std::uint64_t rss,
                                               const std::uint64_t written) {
    processes::ProcessFacts facts{};
    facts.pid = pid;
    facts.comm = comm;
    facts.uid = uid;
    facts.state = state;
    facts.threads = 2U;
    facts.cpu_ticks = cpu_ticks;
    facts.start_ticks = 1000U + static_cast<std::uint64_t>(pid);
    facts.rss = rss;
    facts.has_io = uid == 1000U;  // another user's I/O is unreadable without root
    facts.io.write_bytes = written;
    return facts;
}

/// A machine of four processes one second apart: "build" busy on 1.5 cores, "editor" large in memory, "copy"
/// writing to disk, and a zombie. The machine's CPU is half busy; 6 of 8 GiB are in use.
void machine(processes::Snapshot& first, processes::Snapshot& second) {
    first.taken_ns = 0;
    second.taken_ns = kSecond;
    first.has_cpu = true;
    second.has_cpu = true;
    first.cpu = platform::CpuTimes{1000U, 800U, 4U};
    second.cpu = platform::CpuTimes{1400U, 1000U, 4U};
    second.has_memory = true;
    second.memory.total = 8192U * kMiB;
    second.memory.available = 2048U * kMiB;
    second.memory.has_available = true;
    second.memory.swap_total = 1024U * kMiB;
    second.memory.swap_free = 768U * kMiB;
    first.processes = {facts_of(10, "build", 1000U, 'R', 0U, 100U * kMiB, 0U),
                       facts_of(20, "editor", 1000U, 'S', 0U, 900U * kMiB, 0U),
                       facts_of(30, "copy", 1000U, 'D', 0U, 10U * kMiB, 0U), facts_of(40, "gone", 0U, 'Z', 0U, 0U, 0U)};
    second.processes = {facts_of(10, "build", 1000U, 'R', 150U, 100U * kMiB, 0U),
                        facts_of(20, "editor", 1000U, 'S', 20U, 900U * kMiB, 0U),
                        facts_of(30, "copy", 1000U, 'D', 5U, 10U * kMiB, 50U * kMiB),
                        facts_of(40, "gone", 0U, 'Z', 0U, 0U, 0U)};
}

[[nodiscard]] processes::WatchOptions options_of(const processes::WatchSort sort, const std::size_t top) {
    processes::WatchOptions options{};
    options.sort = sort;
    options.top = top;
    options.accounts = {platform::Account{"alice", 1000U, 1000U, "/home/alice", ""}};
    return options;
}

[[nodiscard]] bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE(watch_reads_the_load_average_and_the_sort) {
    const processes::LoadAverage load{processes::parse_loadavg("0.52 1.58 12.05 2/1234 5678\n")};
    REQUIRE(load.known);
    CHECK(load.one > 0.51);
    CHECK(load.one < 0.53);
    CHECK(load.fifteen > 12.04);
    CHECK(processes::load_text(load) == "0.52 1.58 12.05");
    CHECK(!processes::parse_loadavg("").known);
    CHECK(!processes::parse_loadavg("0.5 x 1").known);
    CHECK(!processes::parse_loadavg("0.5 0.6").known);
    CHECK(processes::load_text(processes::LoadAverage{}) == "not known");
    processes::WatchSort sort{processes::WatchSort::kCpu};
    CHECK(processes::parse_watch_sort("memory", sort));
    CHECK(sort == processes::WatchSort::kMemory);
    CHECK(processes::parse_watch_sort("io", sort));
    CHECK(processes::watch_sort_name(sort) == "io");
    CHECK(!processes::parse_watch_sort("disk", sort));
}

TEST_CASE(watch_sample_measures_the_machine_and_its_processes) {
    processes::Snapshot first{};
    processes::Snapshot second{};
    machine(first, second);
    const processes::WatchSample sample{processes::watch_sample(first, second, kTicks,
                                                                processes::LoadAverage{true, 1.0, 2.0, 3.0}, 1700000000,
                                                                options_of(processes::WatchSort::kCpu, 10U))};
    CHECK(sample.has_cpu);
    CHECK(sample.cpu_share > 0.49);
    CHECK(sample.cpu_share < 0.51);
    CHECK(sample.cores == 4U);
    CHECK(sample.memory_used == (6144U * kMiB));
    CHECK(sample.swap_used == (256U * kMiB));
    CHECK(sample.processes == 4U);
    CHECK(sample.threads == 8U);
    CHECK(sample.running == 1U);
    CHECK(sample.zombies == 1U);
    CHECK(sample.stuck == 1U);  // "copy" was in D at both snapshots
    REQUIRE(sample.rows.size() == 4U);
    CHECK(sample.rows[0].name == "build");
    CHECK(sample.rows[0].cpu_core > 1.49);
    CHECK(sample.rows[0].user == "alice");
    CHECK(sample.rows[3].user == "0");  // no account of that uid
    CHECK(!sample.rows[3].has_io);
}

TEST_CASE(watch_sample_sorts_by_what_was_asked_and_keeps_the_top) {
    processes::Snapshot first{};
    processes::Snapshot second{};
    machine(first, second);
    const processes::WatchSample memory{processes::watch_sample(first, second, kTicks, processes::LoadAverage{}, 0,
                                                                options_of(processes::WatchSort::kMemory, 2U))};
    REQUIRE(memory.rows.size() == 2U);
    CHECK(memory.rows[0].name == "editor");
    CHECK(memory.rows[1].name == "build");
    CHECK(memory.processes == 4U);  // the counts are of every process, not only the rows shown
    const processes::WatchSample disk{processes::watch_sample(first, second, kTicks, processes::LoadAverage{}, 0,
                                                              options_of(processes::WatchSort::kIo, 1U))};
    REQUIRE(disk.rows.size() == 1U);
    CHECK(disk.rows[0].name == "copy");
    CHECK(disk.rows[0].write_per_second == (50U * kMiB));
}

TEST_CASE(watch_history_keeps_two_minutes_of_cpu_and_memory) {
    processes::WatchHistory history{};
    processes::WatchSample sample{};
    sample.has_cpu = true;
    for (std::size_t index{0U}; index < (processes::kWatchHistory + 5U); ++index) {
        sample.cpu_share = (index == 3U) ? 0.9 : 0.25;
        sample.memory_used = index;
        history.add(sample);
    }
    CHECK(history.cpu_permille().size() == processes::kWatchHistory);
    CHECK(history.peak_cpu_permille() == 250U);  // the 90% sample was among the oldest five, dropped
    CHECK(history.memory_used().front() == 5U);
    CHECK(history.peak_memory_used() == (processes::kWatchHistory + 4U));
}

TEST_CASE(watch_renders_a_screen_a_line_and_json) {
    processes::Snapshot first{};
    processes::Snapshot second{};
    machine(first, second);
    const processes::WatchSample sample{processes::watch_sample(first, second, kTicks,
                                                                processes::LoadAverage{true, 1.0, 2.0, 3.0}, 1700000000,
                                                                options_of(processes::WatchSort::kCpu, 10U))};
    processes::WatchHistory history{};
    history.add(sample);
    const std::string live{processes::render_watch_screen(sample, history, true, 1U, 0U)};
    CHECK(contains(live, "live: every 1 s"));
    CHECK(contains(live, "CPU"));
    CHECK(contains(live, "50%"));
    CHECK(contains(live, "6.0 GiB of 8.0 GiB"));
    CHECK(contains(live, "load 1.00 2.00 3.00"));
    CHECK(contains(live, "1 running, 1 stuck (D), 1 zombies"));
    CHECK(contains(live, "150%"));  // build: one and a half cores
    CHECK(contains(live, "readable only as root"));
    const std::string once{processes::render_watch_screen(sample, history, false, 1U, 0U)};
    CHECK(contains(once, "measured over 1 s"));
    const std::string narrow{processes::render_watch_screen(sample, history, true, 1U, 20U)};
    CHECK(narrow.find("\n                      ") == std::string::npos);  // no line beyond 20 characters
    const std::string line{processes::render_watch_line(sample)};
    CHECK(contains(line, "2023-11-14T22:13:20Z  cpu 50%"));
    CHECK(contains(line, "busiest: build (pid 10) cpu 150%"));
    const std::string json{processes::render_watch_json(sample, true)};
    CHECK(json.find('\n') == std::string::npos);
    CHECK(contains(json, "\"processes\":4"));
    CHECK(contains(json, "\"load\":["));
    CHECK(contains(json, "\"name\":\"build\""));
    CHECK(contains(processes::render_watch_json(sample, false), "\"schema\": 1"));
    CHECK(processes::state_text('D') == "stuck (D)");
    CHECK(processes::state_text('Z') == "zombie");
}

TEST_CASE(columns_align_cells_that_hold_wide_characters) {
    house::core::Columns columns{{"name", "graph", "end"}};
    columns.add({"a", "▁▂▃", "x"});
    columns.add({"bb", "▁", "y"});
    const std::string text{columns.render()};
    // "graph" is 5 characters wide: "▁▂▃" (3) and "▁" (1) are padded to it, whatever their bytes.
    CHECK(contains(text, "  a     ▁▂▃    x\n"));
    CHECK(contains(text, "  bb    ▁      y\n"));
}

TEST_CASE(watch_job_reports_from_its_second_refresh) {
    processes::ProcessesWatchJob job{platform::SystemRoots{}};
    for (std::uint32_t round{1U}; round <= 2U; ++round) {
        REQUIRE(job.refresh(processes::WatchSort::kMemory, 5U));
        for (std::uint32_t wait{0U}; (wait < 1000U) && job.busy(); ++wait) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        REQUIRE(!job.busy());
        CHECK(job.view().refreshes == (round - 1U));  // the first only takes a snapshot
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
    }
    const processes::WatchView view{job.view()};
    CHECK(view.sample.processes > 0U);
    CHECK(view.sample.rows.size() <= 5U);
    CHECK(view.history.cpu_permille().size() == 1U);
}
