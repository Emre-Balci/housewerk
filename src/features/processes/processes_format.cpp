#include "features/processes/processes_format.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/clock.hpp"
#include "core/columns.hpp"
#include "core/format.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"

namespace house::processes {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kShownPids{4U};

[[nodiscard]] std::string seconds_text(const double seconds) {
    return fill(tr("{0} s"), {std::to_string(std::lround(seconds))});
}

}  // namespace

std::vector<std::string> check_notes(const CheckSummary& summary) {
    std::vector<std::string> notes{};
    if (!summary.root) {
        notes.emplace_back(
            tr("Other users' details (open files, disk use, network, environment) need root: processes "
               "of other users were checked by name and CPU only."));
    }
    if (!summary.has_sockets) {
        notes.emplace_back(tr("The network figures were not available on this system."));
    }
    return notes;
}

bool has_serious(const std::vector<Finding>& findings) noexcept {
    return std::any_of(findings.begin(), findings.end(),
                       [](const Finding& finding) { return finding.severity != Severity::kNote; });
}

std::string pids_text(const std::vector<std::int32_t>& pids) {
    if (pids.empty()) {
        return std::string{tr("no process")};
    }
    std::string list{};
    const std::size_t shown{std::min(pids.size(), kShownPids)};
    for (std::size_t index{0U}; index < shown; ++index) {
        list += ((index == 0U) ? "" : ", ") + std::to_string(pids[index]);
    }
    if (pids.size() == 1U) {
        return fill(tr("pid {0}"), {list});
    }
    if (pids.size() > shown) {
        return fill(tr("pids {0} and {1} more"), {list, std::to_string(pids.size() - shown)});
    }
    return fill(tr("pids {0}"), {list});
}

std::string render_check_text(const std::vector<Finding>& findings, const CheckSummary& summary) {
    std::string text{fill(tr("Checked {0} processes over {1}."),
                          {std::to_string(summary.processes), seconds_text(summary.seconds)})};
    text += "\n";
    if (findings.empty()) {
        text += tr("Nothing stands out.");
    } else {
        text += tr("These are worth a look, not proof: each can be harmless, and the detail says why.");
    }
    text += "\n";
    constexpr std::array<Severity, 3U> kOrder{Severity::kSuspicious, Severity::kWarning, Severity::kNote};
    for (const Severity severity : kOrder) {
        bool header{false};
        for (const Finding& finding : findings) {
            if (finding.severity != severity) {
                continue;
            }
            if (!header) {
                std::string title{severity_name(severity)};
                title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
                text += "\n" + title + "\n";
                header = true;
            }
            text += fill(tr("  {0} ({1}): {2}"), {finding.name, pids_text(finding.pids), finding.title}) + "\n";
            text += "      " + finding.detail + "\n";
        }
    }
    const std::vector<std::string> notes{check_notes(summary)};
    for (const std::string& note : notes) {
        text += "\n" + fill(tr("Note: {0}"), {note});
    }
    return text;
}

std::string render_check_json(const std::vector<Finding>& findings, const CheckSummary& summary) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("seconds");
        writer.number(summary.seconds, 1U);
        writer.key("processes");
        writer.unsigned_number(summary.processes);
        writer.key("findings");
        writer.begin_array();
        for (const Finding& finding : findings) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("kind");
            writer.string(kind_name(finding.kind));
            writer.key("severity");
            writer.string(severity_name(finding.severity));
            writer.key("pids");
            writer.begin_array(takt::JsonLayout::kInline);
            for (const std::int32_t pid : finding.pids) {
                writer.signed_number(pid);
            }
            writer.end_array();
            writer.key("name");
            writer.string(finding.name);
            writer.key("title");
            writer.string(finding.title);
            writer.key("detail");
            writer.string(finding.detail);
            writer.end_object();
        }
        writer.end_array();
        writer.key("notes");
        writer.begin_array();
        for (const std::string& note : check_notes(summary)) {
            writer.string(note);
        }
        writer.end_array();
        writer.end_object();
    });
}

namespace {

constexpr double kPercent{100.0};
constexpr double kPermilleToPercent{10.0};
/// "CPU     1023% " and "  peak 1023%" around the sparkline.
constexpr std::size_t kAroundSparkline{44U};
constexpr std::size_t kDefaultSparkline{60U};

[[nodiscard]] std::string percent_text(const double share) {
    return std::to_string(std::lround(share * kPercent)) + "%";
}

[[nodiscard]] std::string io_text(const WatchRow& row, const std::uint64_t bytes) {
    return row.has_io ? (core::format_bytes(bytes) + "/s") : std::string{"-"};
}

/// The machine's lines: CPU and memory with sparklines and peaks, then the load and the counts.
[[nodiscard]] std::string machine_lines(const WatchSample& sample, const WatchHistory& history,
                                        const std::uint32_t width) {
    const std::size_t room{(width > kAroundSparkline) ? (width - kAroundSparkline) : kDefaultSparkline};
    const std::size_t blocks{std::min(room, kWatchHistory)};
    core::Columns machine{{std::string{}, std::string{}, std::string{}, std::string{}}};
    machine.add({std::string{tr("CPU")}, sample.has_cpu ? percent_text(sample.cpu_share) : std::string{"-"},
                 core::sparkline(history.cpu_permille(), blocks),
                 fill(tr("peak {0}"), {std::to_string(std::lround(static_cast<double>(history.peak_cpu_permille()) /
                                                                  kPermilleToPercent)) +
                                       "%"})});
    machine.add({std::string{tr("Memory")},
                 sample.has_memory ? fill(tr("{0} of {1}"), {core::format_bytes(sample.memory_used),
                                                             core::format_bytes(sample.memory_total)})
                                   : std::string{"-"},
                 core::sparkline(history.memory_used(), blocks),
                 fill(tr("peak {0}"), {core::format_bytes(history.peak_memory_used())})});
    const std::string rendered{machine.render()};
    std::string text{rendered.substr(rendered.find('\n') + 1U)};  // the header row of these columns is empty
    text += "  " +
            fill(tr("{0} cores; load {1}; swap {2} of {3}"),
                 {std::to_string(sample.cores), load_text(sample.load), core::format_bytes(sample.swap_used),
                  core::format_bytes(sample.swap_total)}) +
            "\n";
    text += "  " +
            fill(tr("{0} processes ({1} threads): {2} running, {3} stuck (D), {4} zombies"),
                 {std::to_string(sample.processes), std::to_string(sample.threads), std::to_string(sample.running),
                  std::to_string(sample.stuck), std::to_string(sample.zombies)}) +
            "\n";
    return text;
}

}  // namespace

std::string core_percent_text(const double cores) {
    return percent_text(cores);
}

std::string load_text(const LoadAverage& load) {
    if (!load.known) {
        return std::string{tr("not known")};
    }
    std::array<char, 64U> text{};
    static_cast<void>(std::snprintf(text.data(), text.size(), "%.2f %.2f %.2f", load.one, load.five, load.fifteen));
    return std::string{text.data()};
}

std::string state_text(const char state) {
    switch (state) {
        case 'R':
            return std::string{tr("running")};
        case 'S':
            return std::string{tr("sleeping")};
        case 'D':
            return std::string{tr("stuck (D)")};
        case 'T':
        case 't':
            return std::string{tr("stopped")};
        case 'Z':
            return std::string{tr("zombie")};
        case 'I':
            return std::string{tr("idle")};
        default:
            break;
    }
    std::string letter{};  // not {1U, state}: braces would make that two characters
    letter += state;
    return letter;
}

std::string render_watch_screen(const WatchSample& sample, const WatchHistory& history, const bool live,
                                const std::uint32_t interval, const std::uint32_t width) {
    std::string text{
        live ? fill(tr("The processes, live: every {0} s, Ctrl+C ends. {1}"),
                    {std::to_string(interval), core::format_utc(sample.wall_seconds)})
             : fill(tr("The processes, measured over {0} s."), {std::to_string(std::lround(sample.seconds))})};
    text += "\n\n" + machine_lines(sample, history, width);
    text += "\n" + fill(tr("Busiest by {0}"), {std::string{watch_sort_name(sample.sort)}}) + "\n";
    core::Columns rows{{std::string{tr("PID")}, std::string{tr("Program")}, std::string{tr("User")},
                        std::string{tr("State")}, std::string{tr("CPU")}, std::string{tr("Memory")},
                        std::string{tr("Read")}, std::string{tr("Write")}, std::string{tr("Threads")}}};
    for (const WatchRow& row : sample.rows) {
        rows.add({std::to_string(row.pid), row.name, row.user, state_text(row.state), core_percent_text(row.cpu_core),
                  core::format_bytes(row.rss), io_text(row, row.read_per_second), io_text(row, row.write_per_second),
                  std::to_string(row.threads)});
    }
    text += rows.render();
    if (std::any_of(sample.rows.begin(), sample.rows.end(), [](const WatchRow& row) { return !row.has_io; })) {
        text += "\n" + std::string{tr("Note: \"-\": another user's disk use is readable only as root.")} + "\n";
    }
    return core::cut_lines(text, width);
}

std::string render_watch_line(const WatchSample& sample) {
    std::string line{
        fill(tr("{0}  cpu {1}  memory {2}  load {3}  processes {4}"),
             {core::format_utc(sample.wall_seconds), sample.has_cpu ? percent_text(sample.cpu_share) : std::string{"-"},
              core::format_bytes(sample.memory_used), load_text(sample.load), std::to_string(sample.processes)})};
    if (!sample.rows.empty()) {
        const WatchRow& busiest{sample.rows.front()};
        line += "  " + fill(tr("busiest: {0} (pid {1}) cpu {2} memory {3}"),
                            {busiest.name, std::to_string(busiest.pid), core_percent_text(busiest.cpu_core),
                             core::format_bytes(busiest.rss)});
    }
    return line;
}

std::string render_watch_json(const WatchSample& sample, const bool one_line) {
    std::string text{core::write_json(one_line ? 0U : 2U, [&sample](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("time");
        writer.string(core::format_utc(sample.wall_seconds));
        writer.key("seconds");
        writer.number(sample.seconds, 1U);
        writer.key("cores");
        writer.unsigned_number(sample.cores);
        if (sample.has_cpu) {
            writer.key("cpu_share");
            writer.number(sample.cpu_share, 3U);
        }
        writer.key("memory_total");
        writer.unsigned_number(sample.memory_total);
        writer.key("memory_used");
        writer.unsigned_number(sample.memory_used);
        writer.key("swap_used");
        writer.unsigned_number(sample.swap_used);
        if (sample.load.known) {
            writer.key("load");
            writer.begin_array(takt::JsonLayout::kInline);
            writer.number(sample.load.one, 2U);
            writer.number(sample.load.five, 2U);
            writer.number(sample.load.fifteen, 2U);
            writer.end_array();
        }
        writer.key("processes");
        writer.unsigned_number(sample.processes);
        writer.key("threads");
        writer.unsigned_number(sample.threads);
        writer.key("running");
        writer.unsigned_number(sample.running);
        writer.key("stuck");
        writer.unsigned_number(sample.stuck);
        writer.key("zombies");
        writer.unsigned_number(sample.zombies);
        writer.key("sort");
        writer.string(watch_sort_name(sample.sort));
        writer.key("top");
        writer.begin_array();
        for (const WatchRow& row : sample.rows) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("pid");
            writer.signed_number(row.pid);
            writer.key("name");
            writer.string(row.name);
            writer.key("user");
            writer.string(row.user);
            writer.key("state");
            writer.string(std::string(1U, row.state));
            writer.key("cpu_cores");
            writer.number(row.cpu_core, 3U);
            writer.key("rss");
            writer.unsigned_number(row.rss);
            if (row.has_io) {
                writer.key("read_per_second");
                writer.unsigned_number(row.read_per_second);
                writer.key("write_per_second");
                writer.unsigned_number(row.write_per_second);
            }
            writer.key("threads");
            writer.unsigned_number(row.threads);
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    })};
    if (one_line && !text.empty() && (text.back() == '\n')) {
        text.pop_back();  // JSON Lines: the line end is the caller's
    }
    return text;
}

}  // namespace house::processes
