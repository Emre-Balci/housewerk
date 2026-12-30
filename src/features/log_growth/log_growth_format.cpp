#include "features/log_growth/log_growth_format.hpp"

#include <algorithm>

#include "core/format.hpp"
#include "core/text.hpp"

namespace house::loggrowth {

using core::fill;
using core::format_bytes;
using core::tr;

namespace {

constexpr std::size_t kColumn{12U};
constexpr std::int64_t kHour{3600};

[[nodiscard]] std::string padded(std::string text) {
    if (text.size() < kColumn) {
        text.append(kColumn - text.size(), ' ');
    } else {
        text += ' ';
    }
    return text;
}

void render_logs(const Report& report, const std::size_t top, std::string& text) {
    text += tr("Fastest growing");
    text += '\n';
    text += "  ";
    text += padded(std::string{tr("A day")});
    text += padded(std::string{tr("Size")});
    text += tr("Log");
    text += '\n';
    const std::size_t shown{std::min(top, report.logs.size())};
    for (std::size_t index{0U}; index < shown; ++index) {
        const Log& log{report.logs[index]};
        text += "  ";
        text += padded((log.source == Source::kNone) ? std::string{"-"} : format_bytes(log.per_day));
        text += padded(format_bytes(log.total_bytes()));
        text += log.path;
        text += " (";
        text += how_measured(log);
        if (!log.journal && (log.rotated > 0U)) {
            text +=
                fill(tr("; rotated copies: {0}, {1}"), {std::to_string(log.rotated), format_bytes(log.rotated_bytes)});
        }
        text += ")\n";
    }
    if (report.logs.size() > shown) {
        text += fill(tr("  ... and {0} more logs (--top=N lists more)"), {std::to_string(report.logs.size() - shown)});
        text += '\n';
    }
}

void render_limits(const Report& report, std::string& text) {
    text += '\n';
    text += tr("Limits");
    text += '\n';
    const JournaldLimits& journald{report.journald};
    if ((journald.storage == "volatile") || (journald.storage == "none")) {
        text += fill(tr("  Journal: Storage={0}: nothing is kept on disk."), {journald.storage});
    } else if (journald.max_use_set) {
        text +=
            fill(tr("  Journal: SystemMaxUse={0} (in {1})."), {format_bytes(journald.max_use), journald.max_use_file});
    } else if (report.journal_limit.bytes > 0U) {
        text += fill(tr("  Journal: SystemMaxUse is not set: journald's default, 10% of the file system up to 4 GiB, "
                        "is {0} here."),
                     {format_bytes(report.journal_limit.bytes)});
    } else {
        text += tr("  Journal: SystemMaxUse is not set: journald's default, 10% of the file system up to 4 GiB.");
    }
    text += '\n';
    if (journald.max_retention > 0) {
        text += fill(tr("  Journal: entries older than {0} are removed (MaxRetentionSec)."),
                     {span_text(journald.max_retention)});
        text += '\n';
    }
    if (report.rotate.installed) {
        text += fill(tr("  logrotate: {0} rules, from /etc/logrotate.conf and what it includes."),
                     {std::to_string(report.rotate.rules.size())});
    } else {
        text += tr("  logrotate: not installed (no /etc/logrotate.conf).");
    }
    text += '\n';
}

void render_advice(const Report& report, std::string& text) {
    text += '\n';
    text += tr("Advice (Housewerk changes none of these files)");
    text += '\n';
    if (report.advice.empty()) {
        text += tr("  Nothing to change: the limits keep these logs in check at their present rates.");
        text += '\n';
    }
    std::size_t number{0U};
    for (const Advice& advice : report.advice) {
        ++number;
        text += fill(tr("  {0}. {1}"), {std::to_string(number), advice.why});
        text += '\n';
        if (!advice.lines.empty()) {
            text += advice.file.empty() ? std::string{tr("     Run:")} : fill(tr("     In {0}:"), {advice.file});
            text += '\n';
            std::size_t start{0U};
            // Each pass takes one line of the advice: at most lines.size() + 1 passes.
            for (std::size_t pass{0U}; (start <= advice.lines.size()) && (pass <= advice.lines.size()); ++pass) {
                std::size_t end{advice.lines.find('\n', start)};
                if (end == std::string::npos) {
                    end = advice.lines.size();
                }
                text += "         ";
                text.append(advice.lines, start, end - start);
                text += '\n';
                start = end + 1U;
            }
        }
        if (!advice.note.empty()) {
            text += "     ";
            text += advice.note;
            text += '\n';
        }
    }
}

void render_notes(const Report& report, std::string& text) {
    text += '\n';
    text += tr("Rates are estimates from the files' times until this command's own samples cover a day.");
    text += '\n';
    if (report.samples_saved) {
        text += fill(tr("Sizes are kept in {0} (the most for one log: {1} runs)."),
                     {report.samples_file, std::to_string(report.samples_runs)});
        text += '\n';
    } else if (!report.samples_file.empty()) {
        text += fill(tr("The sizes could not be kept in {0}."), {report.samples_file});
        text += '\n';
    } else {
        // Nowhere to keep them: nothing to say.
    }
    if (report.truncated) {
        text += fill(tr("Only the first {0} logs were read."), {std::to_string(kMaxLogs)});
        text += '\n';
    }
    if ((report.unreadable > 0U) && !report.root) {
        text += fill(tr("{0} folders could not be read: run it as root (sudo housewerk log-growth) to see every log."),
                     {std::to_string(report.unreadable)});
        text += '\n';
    }
}

}  // namespace

std::string span_text(const std::int64_t seconds) {
    if (seconds < (2 * kHour)) {
        return std::string{tr("1 hour")};
    }
    if (seconds < (2 * kDaySeconds)) {
        return fill(tr("{0} hours"), {std::to_string(seconds / kHour)});
    }
    return fill(tr("{0} days"), {std::to_string(seconds / kDaySeconds)});
}

std::string how_measured(const Log& log) {
    std::string how{};
    if (log.source == Source::kRotation) {
        how = fill(tr("since its last rotation, {0} ago"), {span_text(log.span)});
    } else if (log.source == Source::kBirth) {
        how = fill(tr("since it was made, {0} ago"), {span_text(log.span)});
    } else if (log.source == Source::kJournal) {
        how = fill(tr("journal: {0} of entries"), {span_text(log.span)});
    } else if (log.source == Source::kSamples) {
        how = fill(tr("measured over {0}"), {span_text(log.span)});
    } else if (log.journal) {
        how = std::string{tr("journal: no rate yet")};
    } else if (!log.current) {
        how = std::string{tr("only rotated copies: nothing writes it now")};
    } else {
        how = std::string{tr("no rate yet")};
    }
    return how;
}

std::string render_text(const Report& report, const std::size_t top) {
    std::string text{fill(
        tr("Logs: {0} in {1} logs, growing about {2} a day."),
        {format_bytes(report.total_bytes), std::to_string(report.logs.size()), format_bytes(report.total_per_day)})};
    text += "\n\n";
    render_logs(report, top, text);
    render_limits(report, text);
    render_advice(report, text);
    render_notes(report, text);
    return text;
}

}  // namespace house::loggrowth
