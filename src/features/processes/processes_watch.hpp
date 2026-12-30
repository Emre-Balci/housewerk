/// @file processes_watch.hpp
/// @brief Live monitoring of the processes (docs/FEATURES.md, 7): one sample per interval from two snapshots of
///        /proc (the machine's CPU and memory, the load, how many processes run, are stuck or are zombies, and the
///        busiest processes), and the recent history of the CPU and the memory for sparklines. Plain data, so
///        `processes --watch`, the TUI, the window's Live tab and the tests share it.

#ifndef HOUSE_FEATURES_PROCESSES_PROCESSES_WATCH_HPP
#define HOUSE_FEATURES_PROCESSES_PROCESSES_WATCH_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "features/processes/sample.hpp"
#include "platform/system_roots.hpp"
#include "platform/users.hpp"

namespace house::processes {

/// What the busiest processes are sorted by.
enum class WatchSort : std::uint8_t { kCpu, kMemory, kIo };

/// @return the sort named @p text ("cpu", "memory", "io"); false for any other.
[[nodiscard]] bool parse_watch_sort(std::string_view text, WatchSort& sort) noexcept;
[[nodiscard]] std::string_view watch_sort_name(WatchSort sort) noexcept;

/// The load average of /proc/loadavg: processes running or waiting to run (and in uninterruptible sleep), averaged.
struct LoadAverage final {
    bool known{false};
    double one{0.0};
    double five{0.0};
    double fifteen{0.0};
};

/// Parses "0.52 0.58 0.59 2/1234 5678". Unknown (known false) when it does not parse.
[[nodiscard]] LoadAverage parse_loadavg(std::string_view text) noexcept;
[[nodiscard]] LoadAverage read_loadavg(const platform::SystemRoots& roots);

/// One process over the interval.
struct WatchRow final {
    std::int32_t pid{0};
    std::string name;  ///< the kernel's name (comm)
    std::uint32_t uid{0};
    std::string user;  ///< the account of uid; the number when it has none
    char state{'?'};
    double cpu_core{0.0};  ///< in cores: 1.0 is one core busy all the interval
    std::uint64_t rss{0};
    std::uint64_t swap{0};
    bool has_io{false};  ///< another user's I/O is readable only as root
    std::uint64_t read_per_second{0};
    std::uint64_t write_per_second{0};
    std::uint32_t threads{0};
    std::uint64_t start_ticks{0};  ///< with the pid, its identity (to signal it only if it is still this one)
};

/// The machine and its busiest processes over one interval.
struct WatchSample final {
    std::int64_t wall_seconds{0};  ///< core::wall_now() when taken
    double seconds{0.0};
    std::uint32_t cores{0};
    bool has_cpu{false};
    double cpu_share{0.0};  ///< of the whole machine, 0 to 1
    bool has_memory{false};
    std::uint64_t memory_total{0};
    std::uint64_t memory_used{0};  ///< what programs hold: total minus available
    std::uint64_t swap_total{0};
    std::uint64_t swap_used{0};
    LoadAverage load;
    std::size_t processes{0};
    std::size_t threads{0};
    std::size_t running{0};  ///< state R
    std::size_t stuck{0};    ///< in uninterruptible sleep (D) at both snapshots
    std::size_t zombies{0};  ///< state Z
    WatchSort sort{WatchSort::kCpu};
    std::vector<WatchRow> rows;  ///< the busiest by sort, at most the top asked for
};

struct WatchOptions final {
    WatchSort sort{WatchSort::kCpu};
    std::size_t top{10U};
    std::vector<platform::Account> accounts;  ///< for user names
};

/// The sample of the interval between @p first and @p second (of the same machine, in that order).
/// @p ticks_per_second: clock_ticks_per_second(). @p wall_seconds: when it was taken, for the screen and JSON.
[[nodiscard]] WatchSample watch_sample(const Snapshot& first, const Snapshot& second, std::uint64_t ticks_per_second,
                                       const LoadAverage& load, std::int64_t wall_seconds, const WatchOptions& options);

/// Samples kept for the sparklines (two minutes at one a second).
inline constexpr std::size_t kWatchHistory{120U};

/// The CPU share (in thousandths) and the memory in use of the last kWatchHistory samples, oldest first.
class WatchHistory final {
public:
    void add(const WatchSample& sample);
    [[nodiscard]] const std::vector<std::uint64_t>& cpu_permille() const noexcept {
        return cpu_;
    }
    [[nodiscard]] const std::vector<std::uint64_t>& memory_used() const noexcept {
        return memory_;
    }
    [[nodiscard]] std::uint64_t peak_cpu_permille() const noexcept;
    [[nodiscard]] std::uint64_t peak_memory_used() const noexcept;

private:
    std::vector<std::uint64_t> cpu_;
    std::vector<std::uint64_t> memory_;
};

/// The snapshot options of the live view: no details (executable, environment, descriptors), which a live view does
/// not show and which would read several files more per process each interval; no TCP table.
[[nodiscard]] SnapshotOptions watch_snapshot_options();

}  // namespace house::processes

#endif  // HOUSE_FEATURES_PROCESSES_PROCESSES_WATCH_HPP
