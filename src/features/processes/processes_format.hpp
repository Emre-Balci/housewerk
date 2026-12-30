/// @file processes_format.hpp
/// @brief The process check's findings as text and as JSON, for `housewerk check-processes` (and the panel's
/// sentences).

#ifndef HOUSE_FEATURES_PROCESSES_PROCESSES_FORMAT_HPP
#define HOUSE_FEATURES_PROCESSES_PROCESSES_FORMAT_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "features/processes/processes_watch.hpp"
#include "features/processes/rules.hpp"

namespace house::processes {

/// What the findings were made from.
struct CheckSummary final {
    double seconds{0.0};  ///< the length of the sample
    std::size_t processes{0U};
    bool root{false};         ///< other users' details were readable
    bool has_sockets{false};  ///< the network figures were available
};

/// "Other users' details need root..." and the like: what the check could not see.
[[nodiscard]] std::vector<std::string> check_notes(const CheckSummary& summary);

/// @return whether any finding is a warning or suspicious (the command's exit code 1).
[[nodiscard]] bool has_serious(const std::vector<Finding>& findings) noexcept;

/// "pid 123" or "pids 123, 456 and 2 more".
[[nodiscard]] std::string pids_text(const std::vector<std::int32_t>& pids);

[[nodiscard]] std::string render_check_text(const std::vector<Finding>& findings, const CheckSummary& summary);
[[nodiscard]] std::string render_check_json(const std::vector<Finding>& findings, const CheckSummary& summary);

/// A process's CPU as top shows it: 100% is one core busy all the time ("152%" on two cores).
[[nodiscard]] std::string core_percent_text(double cores);
/// "0.52 0.58 0.59": the load over 1, 5 and 15 minutes; "not known" without /proc/loadavg.
[[nodiscard]] std::string load_text(const LoadAverage& load);
/// The state letter in words: "running", "sleeping", "stuck (D)", "stopped", "zombie"...
[[nodiscard]] std::string state_text(char state);

/// The screen of `processes` (and, live, of `processes --watch` on a terminal): the machine's CPU and memory with
/// their sparklines and peaks, the load, the counts, and the busiest processes. @p live: the title of the live view
/// (with @p interval) instead of the one of a single measurement. @p width: the terminal's columns (0: unknown);
/// lines are cut to it so a redraw never wraps.
[[nodiscard]] std::string render_watch_screen(const WatchSample& sample, const WatchHistory& history, bool live,
                                              std::uint32_t interval, std::uint32_t width);
/// One line per sample, for a pipe or a log: time, CPU, memory, load, the busiest process.
[[nodiscard]] std::string render_watch_line(const WatchSample& sample);
/// One sample as JSON: one line (JSON Lines) when @p one_line, else indented.
[[nodiscard]] std::string render_watch_json(const WatchSample& sample, bool one_line);

}  // namespace house::processes

#endif  // HOUSE_FEATURES_PROCESSES_PROCESSES_FORMAT_HPP
