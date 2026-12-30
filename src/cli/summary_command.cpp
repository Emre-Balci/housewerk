// `housewerk summary [--json] [scan's options]`: this machine at a glance (docs/FEATURES.md, 9, item 8): what the
// cleaner could free by group, the free space of each local file system, and what needs a restart or a reboot. It
// only reads. `housewerk fleet` runs `housewerk summary --json` on each server and adds the answers up.

#include "cli/summary_command.hpp"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>

#include "cli/engine_run.hpp"
#include "cli/selection.hpp"
#include "core/app_info.hpp"
#include "core/clock.hpp"
#include "core/format.hpp"
#include "core/summary.hpp"
#include "core/text.hpp"
#include "features/restart/restart.hpp"
#include "platform/mounts.hpp"
#include "platform/system_roots.hpp"

namespace house::cli {

using core::fill;
using core::format_bytes;
using core::tr;

namespace {

constexpr std::size_t kHostNameBytes{256U};

[[nodiscard]] std::string host_name() {
    std::array<char, kHostNameBytes + 1U> name{};
    if (::gethostname(name.data(), kHostNameBytes) != 0) {
        return std::string{};
    }
    return std::string{name.data()};
}

[[nodiscard]] bool counted(const core::Measurement& measurement) noexcept {
    return (measurement.state == core::MeasureState::kMeasured) || (measurement.state == core::MeasureState::kPartial);
}

/// Adds the scan of @p session's items at @p indexes to @p summary.
void add_scan(const core::Session& session, const std::vector<std::size_t>& indexes,
              const std::vector<core::Measurement>& measurements, core::MachineSummary& summary) {
    const std::size_t count{std::min(indexes.size(), measurements.size())};
    for (std::size_t position{0U}; position < count; ++position) {
        const core::Item& item{session.items()[indexes[position]]};
        const core::Measurement& measurement{measurements[position]};
        if (!counted(measurement)) {
            summary.unmeasured += (measurement.state != core::MeasureState::kAbsent) ? 1U : 0U;
            continue;
        }
        if (!item.count_in_total || !measurement.has_content()) {
            continue;
        }
        const std::string group{core::group_name(item.group)};
        auto found{std::find_if(summary.groups.begin(), summary.groups.end(),
                                [&group](const core::SummaryGroup& entry) { return entry.group == group; })};
        if (found == summary.groups.end()) {
            summary.groups.push_back(core::SummaryGroup{group, 0U, 0U});
            found = summary.groups.end() - 1;
        }
        found->bytes += measurement.bytes;
        ++found->items;
        summary.bytes += measurement.bytes;
        ++summary.items;
    }
}

void add_file_systems(core::MachineSummary& summary) {
    const Expected<std::vector<platform::Mount>> mounts{platform::read_mounts(platform::SystemRoots{})};
    if (!mounts.has_value()) {
        return;
    }
    for (const platform::Mount& mount : platform::local_file_systems(mounts.value())) {
        if (mount.read_only) {
            continue;  // nothing fills it: a mounted image, a snap
        }
        const takt::Result<platform::Space> space{platform::space_of(mount.mount_point)};
        if (space.has_value() && (space.value().total > 0U) &&
            (summary.file_systems.size() < core::kMaxSummaryEntries)) {
            summary.file_systems.push_back(
                core::SummaryFileSystem{mount.mount_point, space.value().total, space.value().available});
        }
    }
}

void add_restart(const bool root, core::MachineSummary& summary) {
    const restart::Report report{restart::check(platform::SystemRoots{}, root, ::getpid())};
    const restart::Counts counts{restart::count(report)};
    summary.restart.services = counts.services;
    summary.restart.user_services = counts.user_services;
    summary.restart.sessions = counts.sessions;
    summary.restart.programs = counts.programs;
    summary.restart.reboot = report.reboot.needed();
    summary.restart.unreadable = report.unreadable;
}

/// @return the free share of @p file_system in whole percent.
[[nodiscard]] std::uint64_t free_percent(const core::SummaryFileSystem& file_system) noexcept {
    return (file_system.total == 0U) ? 0U : ((file_system.available * 100U) / file_system.total);
}

[[nodiscard]] std::string render_text(const core::MachineSummary& summary) {
    std::string text{fill(summary.root ? tr("{0} (Housewerk {1}, as root)") : tr("{0} (Housewerk {1})"),
                          {summary.host, summary.version})};
    text += '\n';
    text += fill(tr("Could free: {0} in {1} items"), {format_bytes(summary.bytes), std::to_string(summary.items)});
    for (const core::SummaryGroup& group : summary.groups) {
        text += fill(tr("; {0} {1}"), {group.group, format_bytes(group.bytes)});
    }
    if (!summary.complete) {
        text += tr(" (the scan was stopped: it took too long)");
    }
    text += '\n';
    text += tr("Free space:");
    for (const core::SummaryFileSystem& file_system : summary.file_systems) {
        text += fill(tr(" {0} {1}% free ({2});"), {file_system.mount, std::to_string(free_percent(file_system)),
                                                   format_bytes(file_system.available)});
    }
    text += '\n';
    const core::SummaryRestart& restart{summary.restart};
    if (restart.restarts() == 0U) {
        text += tr("Restarts: none needed");
    } else {
        text += fill(tr("Restarts: {0} services, {1} user services, {2} sessions, {3} programs (housewerk "
                        "check-restart says which)"),
                     {std::to_string(restart.services), std::to_string(restart.user_services),
                      std::to_string(restart.sessions), std::to_string(restart.programs)});
    }
    text += restart.reboot ? tr("; a reboot is needed") : tr("; no reboot needed");
    if (restart.unreadable > 0U) {
        text +=
            fill(tr(" ({0} processes of other users not read: run it as root)"), {std::to_string(restart.unreadable)});
    }
    return text;
}

[[nodiscard]] takt::Status run_summary(const CliContext& context, const takt::CommandArguments& arguments,
                                       const takt::CommandOutput& out) {
    CommandOptions options{};
    std::string error{};
    takt::Status status{parse_command_options(CommandKind::kScan, arguments.tokens(), options, error)};
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: summary: {0}"), {error}));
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
    core::MachineSummary summary{};
    summary.complete = scan_indexes(*session, indexes, context, false, measurements);
    if (context.cancelled()) {
        context.error(tr("cancelled"));
        return takt::Status::kInterrupted;
    }
    summary.host = host_name();
    summary.version = std::string{core::version()};
    summary.light = context.light;
    summary.root = ::geteuid() == 0U;
    summary.time = core::wall_now();
    add_scan(*session, indexes, measurements, summary);
    add_file_systems(summary);
    add_restart(summary.root, summary);
    if (options.json) {
        const std::string json{core::summary_json(summary, 2U)};
        if (json.empty()) {
            context.error(tr("error: the result could not be written as JSON"));
            return takt::Status::kSystemError;
        }
        out.line(json);
    } else {
        out.line(render_text(summary));
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status add_summary_command(CliContext& context) noexcept {
    return context.commands.add(
        "summary",
        tr("This machine at a glance: what the cleaner could free, free space, restarts and reboot (changes nothing)"),
        tr("[--json] [--group=G,..] [--tag=T,..] [--mount=PATH] [--user=U,.. | --all-users] [--custom-items=FILE]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_summary(context, arguments, out);
        });
}

}  // namespace house::cli
