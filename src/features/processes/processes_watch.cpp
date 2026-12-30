#include "features/processes/processes_watch.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <utility>

#include "platform/proc.hpp"
#include "takt/protocol/text.hpp"

namespace house::processes {

namespace {

constexpr std::size_t kLoadavgBytes{256U};
constexpr std::size_t kLoadFields{3U};
constexpr double kPermille{1000.0};

void push_bounded(std::vector<std::uint64_t>& values, const std::uint64_t value) {
    if (values.size() >= kWatchHistory) {
        values.erase(values.begin());
    }
    values.push_back(value);
}

[[nodiscard]] std::uint64_t peak(const std::vector<std::uint64_t>& values) noexcept {
    return values.empty() ? 0U : *std::max_element(values.begin(), values.end());
}

/// A decimal such as "0.52" (the load average's form). @return false for anything else.
[[nodiscard]] bool parse_decimal(const std::string_view text, double& value) noexcept {
    const std::size_t dot{text.find('.')};
    const std::string_view whole{text.substr(0U, dot)};
    const std::string_view fraction{(dot == std::string_view::npos) ? std::string_view{} : text.substr(dot + 1U)};
    const takt::Result<std::uint64_t> integer{
        takt::parse_unsigned<std::uint64_t>(takt::Span<const char>{whole.data(), whole.size()})};
    if (!integer.has_value()) {
        return false;
    }
    double result{static_cast<double>(integer.value())};
    double scale{0.1};
    for (const char digit : fraction) {
        if ((digit < '0') || (digit > '9')) {
            return false;
        }
        result += static_cast<double>(digit - '0') * scale;
        scale /= 10.0;
    }
    value = result;
    return true;
}

[[nodiscard]] const ProcessFacts* find_facts(const std::vector<ProcessFacts>& processes, const std::int32_t pid) {
    const auto found{
        std::lower_bound(processes.begin(), processes.end(), pid,
                         [](const ProcessFacts& facts, const std::int32_t key) noexcept { return facts.pid < key; })};
    return ((found != processes.end()) && (found->pid == pid)) ? &*found : nullptr;
}

/// The machine's CPU in use between the two snapshots, 0 to 1.
[[nodiscard]] bool machine_cpu(const Snapshot& first, const Snapshot& second, double& share) noexcept {
    if (!first.has_cpu || !second.has_cpu || (second.cpu.total <= first.cpu.total)) {
        return false;
    }
    const std::uint64_t total{second.cpu.total - first.cpu.total};
    const std::uint64_t idle{(second.cpu.idle >= first.cpu.idle) ? (second.cpu.idle - first.cpu.idle) : 0U};
    share = (idle >= total) ? 0.0 : (static_cast<double>(total - idle) / static_cast<double>(total));
    return true;
}

void add_memory(const Snapshot& second, WatchSample& sample) noexcept {
    sample.has_memory = second.has_memory && (second.memory.total > 0U);
    if (!sample.has_memory) {
        return;
    }
    const platform::MemInfo& info{second.memory};
    const std::uint64_t free{info.has_available ? info.available : (info.free + info.buffers + info.cached)};
    sample.memory_total = info.total;
    sample.memory_used = (free < info.total) ? (info.total - free) : 0U;
    sample.swap_total = info.swap_total;
    sample.swap_used = (info.swap_free < info.swap_total) ? (info.swap_total - info.swap_free) : 0U;
}

/// Whether @p left comes before @p right: the busier first by the chosen measure, then the lower pid.
[[nodiscard]] bool busier(const WatchRow& left, const WatchRow& right, const WatchSort sort) noexcept {
    if (sort == WatchSort::kMemory) {
        if (left.rss != right.rss) {
            return left.rss > right.rss;
        }
    } else if (sort == WatchSort::kIo) {
        const std::uint64_t left_io{left.read_per_second + left.write_per_second};
        const std::uint64_t right_io{right.read_per_second + right.write_per_second};
        if (left_io != right_io) {
            return left_io > right_io;
        }
    } else if ((left.cpu_core > right.cpu_core) || (left.cpu_core < right.cpu_core)) {
        return left.cpu_core > right.cpu_core;
    } else {
        // The same CPU: by memory, then pid.
    }
    return (left.rss != right.rss) ? (left.rss > right.rss) : (left.pid < right.pid);
}

[[nodiscard]] std::string name_of(const std::map<std::uint32_t, std::string>& names, const std::uint32_t uid) {
    const auto found{names.find(uid)};
    return (found != names.end()) ? found->second : std::to_string(uid);
}

}  // namespace

bool parse_watch_sort(const std::string_view text, WatchSort& sort) noexcept {
    if (text == "cpu") {
        sort = WatchSort::kCpu;
    } else if (text == "memory") {
        sort = WatchSort::kMemory;
    } else if (text == "io") {
        sort = WatchSort::kIo;
    } else {
        return false;
    }
    return true;
}

std::string_view watch_sort_name(const WatchSort sort) noexcept {
    if (sort == WatchSort::kMemory) {
        return "memory";
    }
    return (sort == WatchSort::kIo) ? std::string_view{"io"} : std::string_view{"cpu"};
}

LoadAverage parse_loadavg(const std::string_view text) noexcept {
    LoadAverage load{};
    std::array<double, kLoadFields> values{};
    std::size_t start{0U};
    for (std::size_t field{0U}; field < kLoadFields; ++field) {
        start = text.find_first_not_of(' ', start);
        if (start == std::string_view::npos) {
            return load;
        }
        const std::size_t end{std::min(text.find_first_of(" \n", start), text.size())};
        if (!parse_decimal(text.substr(start, end - start), values[field])) {
            return load;
        }
        start = end;
    }
    load.known = true;
    load.one = values[0];
    load.five = values[1];
    load.fifteen = values[2];
    return load;
}

LoadAverage read_loadavg(const platform::SystemRoots& roots) {
    const Expected<std::string> text{platform::read_kernel_text(roots.path("/proc/loadavg"), kLoadavgBytes)};
    return text.has_value() ? parse_loadavg(text.value()) : LoadAverage{};
}

WatchSample watch_sample(const Snapshot& first, const Snapshot& second, const std::uint64_t ticks_per_second,
                         const LoadAverage& load, const std::int64_t wall_seconds, const WatchOptions& options) {
    const Sample combined{combine(first, second, ticks_per_second)};
    WatchSample sample{};
    sample.wall_seconds = wall_seconds;
    sample.seconds = combined.seconds;
    sample.cores = combined.cores;
    sample.load = load;
    sample.sort = options.sort;
    sample.has_cpu = machine_cpu(first, second, sample.cpu_share);
    add_memory(second, sample);
    std::map<std::uint32_t, std::string> names{};
    for (const platform::Account& account : options.accounts) {
        static_cast<void>(names.emplace(account.uid, account.name));
    }
    std::vector<WatchRow> rows{};
    rows.reserve(combined.processes.size());
    for (const ProcessSample& process : combined.processes) {
        const ProcessFacts& facts{process.facts};
        ++sample.processes;
        sample.threads += facts.threads;
        sample.running += (facts.state == 'R') ? 1U : 0U;
        sample.zombies += (facts.state == 'Z') ? 1U : 0U;
        sample.stuck += process.stuck ? 1U : 0U;
        WatchRow row{};
        row.pid = facts.pid;
        row.name = facts.comm;
        row.uid = facts.uid;
        row.user = name_of(names, facts.uid);
        row.state = facts.state;
        row.cpu_core = process.cpu_core;
        row.rss = facts.rss;
        row.swap = facts.swap;
        const ProcessFacts* const before{find_facts(first.processes, facts.pid)};
        row.has_io = facts.has_io && (before != nullptr) && before->has_io;
        row.read_per_second = process.read_per_second;
        row.write_per_second = process.write_per_second;
        row.threads = facts.threads;
        row.start_ticks = facts.start_ticks;
        rows.push_back(std::move(row));
    }
    const std::size_t shown{std::min(rows.size(), options.top)};
    const WatchSort sort{options.sort};
    std::partial_sort(rows.begin(), rows.begin() + static_cast<std::ptrdiff_t>(shown), rows.end(),
                      [sort](const WatchRow& left, const WatchRow& right) { return busier(left, right, sort); });
    rows.resize(shown);
    sample.rows = std::move(rows);
    return sample;
}

void WatchHistory::add(const WatchSample& sample) {
    push_bounded(cpu_, sample.has_cpu ? static_cast<std::uint64_t>(sample.cpu_share * kPermille) : 0U);
    push_bounded(memory_, sample.memory_used);
}

std::uint64_t WatchHistory::peak_cpu_permille() const noexcept {
    return peak(cpu_);
}

std::uint64_t WatchHistory::peak_memory_used() const noexcept {
    return peak(memory_);
}

SnapshotOptions watch_snapshot_options() {
    SnapshotOptions options{};
    options.details = false;
    options.sockets = []() { return Expected<std::vector<platform::TcpSocket>>::failure(takt::Status::kNotSupported); };
    return options;
}

}  // namespace house::processes
