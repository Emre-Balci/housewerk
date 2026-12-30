// `housewerk metrics [--output=FILE] [--group=G,..] [--tag=T,..] [--mount=PATH] [--user=U,.. | --all-users]
// [--custom-items=FILE]`: scans like `scan` and writes what the cleaner could free, the scan's own figures and what the
// history says was freed, in the Prometheus text format: to stdout, or atomically to FILE (for node_exporter's
// textfile collector, which reads *.prom files). Reads only. Exit code 0; 1 when the scan hit its time limit (the
// metrics are still written, with housewerk_scan_complete 0); 2 for a bad option; 4 when cancelled (nothing written).

#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "cli/cli_context.hpp"
#include "cli/engine_run.hpp"
#include "cli/selection.hpp"
#include "core/app_info.hpp"
#include "core/clock.hpp"
#include "core/store/atomic_file.hpp"
#include "core/store/history.hpp"
#include "core/text.hpp"
#include "features/metrics/metrics.hpp"
#include "features/metrics/metrics_cli.hpp"
#include "platform/mounts.hpp"
#include "platform/paths.hpp"
#include "platform/system_roots.hpp"
#include "takt/containers/span.hpp"
#include "takt/time/clock.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::string_view kOutputOption{"--output="};
/// The metrics file is read by node_exporter, which usually runs as its own account.
constexpr mode_t kOutputMode{S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH};

/// The command line without --output (whose value goes to @p output): what `scan` would accept.
[[nodiscard]] takt::Status split_output(const CliContext& context, const takt::CommandArguments& arguments,
                                        std::vector<std::string_view>& rest, std::string& output) {
    bool given{false};
    for (const std::string_view token : arguments.tokens()) {
        if (token.substr(0U, kOutputOption.size()) == kOutputOption) {
            const std::string_view value{token.substr(kOutputOption.size())};
            const Expected<std::string> normalized{platform::normalize_path(std::string{value})};
            if (given || value.empty() || (value.front() != '/') || !normalized.has_value()) {
                context.error(tr("error: metrics: --output is given once, as an absolute path without \"..\""));
                return takt::Status::kInvalidArgument;
            }
            output = normalized.value();
            given = true;
        } else if (token == "--json") {
            context.error(tr("error: metrics: the output is the Prometheus text format; use `scan --json` for JSON"));
            return takt::Status::kInvalidArgument;
        } else {
            rest.push_back(token);
        }
    }
    return takt::Status::kOk;
}

/// @return where each file system is mounted, by device: the shortest mount point of a device mounted several times
///         (a bind mount shows the same device again, deeper).
[[nodiscard]] std::map<std::uint64_t, std::string> mount_points() {
    std::map<std::uint64_t, std::string> points{};
    const Expected<std::vector<platform::Mount>> mounts{platform::read_mounts(platform::SystemRoots{})};
    if (mounts.has_value()) {
        for (const platform::Mount& mount : mounts.value()) {
            const auto found{points.find(mount.device)};
            if ((found == points.end()) || (mount.mount_point.size() < found->second.size())) {
                points[mount.device] = mount.mount_point;
            }
        }
    }
    return points;
}

/// Adds the history of @p session to @p snapshot; a history that cannot be read is left out, with a note.
void add_session_history(const CliContext& context, const core::Session& session, metrics::Snapshot& snapshot) {
    const core::History history{session.locations().history_file};
    const Expected<std::vector<core::HistoryEntry>> entries{history.read()};
    if (entries.has_value()) {
        metrics::add_history(snapshot, entries.value());
    } else {
        context.error(fill(tr("note: metrics: the history in {0} could not be read ({1}): its metrics are left out"),
                           {history.file(), takt::to_string(entries.status())}));
    }
}

[[nodiscard]] takt::Status run_metrics(CliContext& context, const takt::CommandArguments& arguments,
                                       const takt::CommandOutput& out) {
    std::vector<std::string_view> rest{};
    std::string output{};
    takt::Status status{split_output(context, arguments, rest, output)};
    if (!takt::is_ok(status)) {
        return status;
    }
    CommandOptions options{};
    std::string error{};
    status = parse_command_options(CommandKind::kScan, takt::Span<const std::string_view>{rest.data(), rest.size()},
                                   options, error);
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: metrics: {0}"), {error}));
        return status;
    }
    const std::unique_ptr<core::Session> session{open_session_for(options, context, status)};
    if (session == nullptr) {
        return status;
    }
    report_issues(*session, context);
    std::uint64_t mount_device{0U};
    status = check_names(options, *session, context, mount_device);
    if (!takt::is_ok(status)) {
        return status;
    }

    const std::vector<std::size_t> indexes{indexes_in(session->items(), options.groups, options.tags)};
    std::vector<core::Measurement> measurements{};
    const takt::TimePoint begin{takt::MonotonicClock::now()};
    const bool complete{scan_indexes(*session, indexes, context, false, measurements)};
    const takt::Duration took{takt::MonotonicClock::now() - begin};
    if (context.cancelled()) {
        context.error(tr("cancelled: no metrics were written"));
        return takt::Status::kInterrupted;
    }

    metrics::Snapshot snapshot{};
    snapshot.complete = complete;
    const auto took_ms{std::chrono::duration_cast<std::chrono::milliseconds>(took).count()};
    snapshot.duration_ms = (took_ms > 0) ? static_cast<std::uint64_t>(took_ms) : 0U;
    snapshot.timestamp = core::wall_now();
    snapshot.version = std::string{core::version()};
    const std::map<std::uint64_t, std::string> points{mount_points()};
    const std::size_t count{std::min(indexes.size(), measurements.size())};
    for (std::size_t position{0U}; position < count; ++position) {
        const core::Measurement& measurement{measurements[position]};
        if ((mount_device != 0U) && (measurement.device != mount_device)) {
            continue;
        }
        const auto point{points.find(measurement.device)};
        const std::string mountpoint{((measurement.device != 0U) && (point != points.end())) ? point->second
                                                                                             : std::string{}};
        metrics::add_measurement(snapshot, core::group_name(session->items()[indexes[position]].group), mountpoint,
                                 measurement);
    }
    add_session_history(context, *session, snapshot);
    const std::string text{metrics::render(snapshot)};

    if (output.empty()) {
        out.write(text);
    } else {
        status = core::write_file_atomically(output, text, kOutputMode);
        if (!takt::is_ok(status)) {
            context.error(
                fill(tr("error: metrics: {0} could not be written ({1})"), {output, takt::to_string(status)}));
            return status;
        }
    }
    if (!complete) {
        context.error(
            tr("note: metrics: the scan took too long and was stopped: housewerk_scan_complete is 0, and the "
               "items not measured are counted in housewerk_scan_unmeasured_items"));
        context.set_outcome(ExitCode::kPartial);
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_metrics_commands(CliContext& context) noexcept {
    return context.commands.add(
        "metrics",
        tr("Scans and writes what the cleaner could free in the Prometheus text format (for node_exporter's textfile "
           "collector)"),
        tr("[--output=FILE] [--group=G,..] [--tag=T,..] [--mount=PATH] [--user=U,.. | --all-users] "
           "[--custom-items=FILE]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_metrics(context, arguments, out);
        });
}

}  // namespace house::cli
