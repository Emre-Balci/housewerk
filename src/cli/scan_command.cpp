// `housewerk scan`: measure the items and print what fills the disk.

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "cli/engine_commands.hpp"
#include "cli/engine_run.hpp"
#include "cli/render.hpp"
#include "cli/selection.hpp"
#include "core/text.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] takt::Status run_scan(const CliContext& context, const takt::CommandArguments& arguments,
                                    const takt::CommandOutput& out) {
    CommandOptions options{};
    std::string error{};
    takt::Status status{parse_command_options(CommandKind::kScan, arguments.tokens(), options, error)};
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: scan: {0}"), {error}));
        return status;
    }
    std::unique_ptr<core::Session> session{open_session_for(options, context, status)};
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
    const bool complete{scan_indexes(*session, indexes, context, !options.json, measurements)};
    if (context.cancelled()) {
        context.error(tr("cancelled"));
        return takt::Status::kInterrupted;
    }
    if (!complete) {
        context.error(tr("note: the scan took too long and was stopped: items not measured are marked as such"));
    }

    std::vector<ScanEntry> entries{};
    const std::size_t count{std::min(indexes.size(), measurements.size())};
    for (std::size_t position{0U}; position < count; ++position) {
        if ((mount_device == 0U) || (measurements[position].device == mount_device)) {
            entries.push_back(ScanEntry{&session->items()[indexes[position]], &measurements[position]});
        }
    }
    sort_for_display(entries);
    if (context.scan_finished) {
        const ScanTotal total{scan_total(entries)};
        context.scan_finished(total.bytes, total.items);
    }

    if (options.json) {
        const std::string json{render_scan_json(entries)};
        if (json.empty()) {
            context.error(tr("error: the result could not be written as JSON"));
            return takt::Status::kSystemError;
        }
        out.line(json);
    } else {
        out.write(render_scan_text(entries, context.terminal.width));
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status add_scan_command(CliContext& context) noexcept {
    return context.commands.add(
        "scan", tr("Measures what the cleaner can remove"),
        tr("[--json] [--group=G,..] [--tag=T,..] [--mount=PATH] [--user=U,.. | --all-users] [--custom-items=FILE]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_scan(context, arguments, out);
        });
}

}  // namespace house::cli
