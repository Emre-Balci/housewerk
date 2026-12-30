#include "features/fleet/fleet_format.hpp"

#include "core/format.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"

namespace house::fleet {

using core::fill;
using core::format_bytes;
using core::tr;

namespace {

/// The schema of `fleet --json`.
constexpr std::uint32_t kFleetSchema{1U};

[[nodiscard]] std::string restarts_cell(const core::SummaryRestart& restart) {
    if (restart.restarts() == 0U) {
        return std::string{tr("none")};
    }
    std::string cell{};
    const auto add{[&cell](const std::uint64_t count, const std::string_view pattern) {
        if (count > 0U) {
            cell += cell.empty() ? "" : ", ";
            cell += fill(pattern, {std::to_string(count)});
        }
    }};
    add(restart.services, tr("{0} services"));
    add(restart.user_services, tr("{0} user services"));
    add(restart.sessions, tr("{0} sessions"));
    add(restart.programs, tr("{0} programs"));
    return cell;
}

}  // namespace

Row row_of(const HostResult& result) {
    Row row{};
    row.server = result.destination;
    if (!result.answered) {
        row.problem = result.problem;
        return row;
    }
    const core::MachineSummary& summary{result.summary};
    if (!summary.host.empty() && (summary.host != result.destination)) {
        row.server += fill(tr(" ({0})"), {summary.host});
    }
    row.could_free = format_bytes(summary.bytes);
    if (!summary.complete) {
        row.could_free += tr(" (stopped)");
    }
    const LowestSpace lowest{lowest_space(summary)};
    row.lowest_space = lowest.mount.empty() ? std::string{"-"}
                                            : fill(tr("{0} {1}% free"), {lowest.mount, std::to_string(lowest.percent)});
    row.restarts = restarts_cell(summary.restart);
    if (!summary.root && (summary.restart.unreadable > 0U)) {
        row.restarts += tr(" (not as root: partial)");
    }
    row.reboot = summary.restart.reboot ? std::string{tr("needed")} : std::string{tr("no")};
    return row;
}

std::vector<std::string> headings() {
    return {std::string{tr("Server")}, std::string{tr("Could free")}, std::string{tr("Least free space")},
            std::string{tr("Restarts")}, std::string{tr("Reboot")}};
}

std::string totals_text(const Totals& totals) {
    std::string text{fill(tr("{0} servers answered, {1} did not."),
                          {std::to_string(totals.answered), std::to_string(totals.failed)})};
    text += '\n';
    text += fill(tr("Together they could free {0} in {1} items"),
                 {format_bytes(totals.bytes), std::to_string(totals.items)});
    std::string groups{};
    for (const auto& group : totals.groups) {
        groups += groups.empty() ? "" : ", ";
        groups += fill(tr("{0} {1}"), {group.first, format_bytes(group.second)});
    }
    if (!groups.empty()) {
        text += fill(tr(" ({0})"), {groups});
    }
    text += '.';
    text += '\n';
    text += fill(tr("{0} need a restart of something, {1} a reboot."),
                 {std::to_string(totals.need_restart), std::to_string(totals.need_reboot)});
    if (totals.incomplete > 0U) {
        text += '\n';
        text += fill(tr("On {0} servers the scan took too long and was stopped: they could free more."),
                     {std::to_string(totals.incomplete)});
    }
    return text;
}

std::string render_json(const std::vector<HostResult>& results) {
    const Totals totals{add_up(results)};
    return core::write_json(2U, [&results, &totals](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("fleet");
        writer.unsigned_number(kFleetSchema);
        writer.key("servers");
        writer.begin_array();
        for (const HostResult& result : results) {
            writer.begin_object();
            writer.key("destination");
            writer.string(result.destination);
            writer.key("answered");
            writer.boolean(result.answered);
            if (result.answered) {
                writer.key("summary");
                core::write_summary(writer, result.summary);
            } else {
                writer.key("problem");
                writer.string(result.problem);
            }
            writer.end_object();
        }
        writer.end_array();
        writer.key("total");
        writer.begin_object();
        writer.key("answered");
        writer.unsigned_number(totals.answered);
        writer.key("failed");
        writer.unsigned_number(totals.failed);
        writer.key("bytes");
        writer.unsigned_number(totals.bytes);
        writer.key("items");
        writer.unsigned_number(totals.items);
        writer.key("groups");
        writer.begin_object(takt::JsonLayout::kInline);
        for (const auto& group : totals.groups) {
            writer.key(group.first);
            writer.unsigned_number(group.second);
        }
        writer.end_object();
        writer.key("need_restart");
        writer.unsigned_number(totals.need_restart);
        writer.key("need_reboot");
        writer.unsigned_number(totals.need_reboot);
        writer.key("incomplete");
        writer.unsigned_number(totals.incomplete);
        writer.end_object();
        writer.end_object();
    });
}

}  // namespace house::fleet
