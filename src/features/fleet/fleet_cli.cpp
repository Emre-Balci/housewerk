// `housewerk fleet [SERVER...] [--servers=A,B] [--hosts=FILE] [--sudo] [--parallel=N] [--timeout=SECONDS] [--json]`
// (docs/FEATURES.md, 9, item 8): `housewerk summary --json` on each server over ssh, several at once, and the answers
// added up. It only reads, there and here. Exit code 0 when every server answered, 1 when some did not, 2 for a bad
// command line, 4 when cancelled.

#include "features/fleet/fleet_cli.hpp"

#include <string>
#include <vector>

#include "cli/format.hpp"
#include "cli/path_argument.hpp"
#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "features/fleet/fleet.hpp"
#include "features/fleet/fleet_format.hpp"
#include "platform/environment.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] std::string_view usage() noexcept {
    return tr("[SERVER...] [--servers=A,B] [--hosts=FILE] [--sudo] [--parallel=N] [--timeout=SECONDS] [--json]");
}

/// Reads the servers of the command line into @p hosts. @return false with the reasons written to errors.
[[nodiscard]] bool read_hosts(const CliContext& context, const takt::CommandArguments& arguments,
                              std::vector<std::string>& hosts) {
    std::vector<std::string> problems{};
    for (std::size_t index{0U}; index < arguments.positional_count(); ++index) {
        fleet::parse_host_list(arguments.positional(index).value_or(""), hosts, problems);
    }
    const takt::Result<std::string_view> list{arguments.option("servers")};
    if (list.has_value()) {
        fleet::parse_host_list(list.value(), hosts, problems);
    }
    const takt::Result<std::string_view> file{arguments.option("hosts")};
    if (file.has_value()) {
        const std::string path{absolute_path_argument(std::string{file.value()})};
        const Expected<std::string> text{path.empty() ? Expected<std::string>::failure(takt::Status::kNotFound)
                                                      : core::read_small_file(path, fleet::kMaxHostsFileBytes)};
        if (!text.has_value()) {
            context.error(fill(tr("error: fleet: the hosts file {0} could not be read ({1})"),
                               {std::string{file.value()}, takt::to_string(text.status())}));
            return false;
        }
        fleet::parse_hosts(text.value(), hosts, problems);
    }
    for (const std::string& problem : problems) {
        context.error(fill(tr("error: fleet: {0}"), {problem}));
    }
    if (problems.empty() && hosts.empty()) {
        context.error(std::string{tr("error: fleet: name the servers, or give --hosts=FILE")});
    }
    return problems.empty() && !hosts.empty();
}

/// Reads the options into @p options and @p json. @return false with the reason written to errors.
[[nodiscard]] bool parse(const CliContext& context, const takt::CommandArguments& arguments,
                         fleet::FleetOptions& options, bool& json) {
    json = arguments.has_flag("json");
    options.sudo = arguments.has_flag("sudo");
    const takt::Result<std::size_t> parallel{
        arguments.unsigned_option<std::size_t>("parallel", fleet::kDefaultParallel)};
    const takt::Result<std::uint32_t> timeout{
        arguments.unsigned_option<std::uint32_t>("timeout", fleet::kDefaultTimeoutSeconds)};
    std::size_t known{arguments.positional_count() + (json ? 1U : 0U) + (options.sudo ? 1U : 0U)};
    for (const char* const name : {"servers", "hosts", "parallel", "timeout"}) {
        known += arguments.option(name).has_value() ? 1U : 0U;
    }
    const bool values_ok{parallel.has_value() && (parallel.value() > 0U) && (parallel.value() <= fleet::kMaxParallel) &&
                         timeout.has_value() && (timeout.value() > 0U) &&
                         (timeout.value() <= fleet::kMaxTimeoutSeconds)};
    if (!values_ok || (known != arguments.tokens().size())) {
        context.error(
            fill(tr("error: fleet takes {0} (--parallel from 1 to 64, --timeout from 1 to 86400)"), {usage()}));
        return false;
    }
    options.parallel = parallel.value();
    options.timeout = std::chrono::seconds{timeout.value()};
    return read_hosts(context, arguments, options.hosts);
}

[[nodiscard]] std::string render_text(const std::vector<fleet::HostResult>& results, const std::uint32_t width) {
    Table table{};
    const std::vector<std::string> headings{fleet::headings()};
    table.column(headings[0], Align::kLeft);
    table.column(headings[1], Align::kRight);
    table.column(headings[2], Align::kLeft);
    table.column(headings[3], Align::kLeft, true);
    table.column(headings[4], Align::kLeft);
    std::string problems{};
    for (const fleet::HostResult& result : results) {
        const fleet::Row row{fleet::row_of(result)};
        if (row.problem.empty()) {
            table.row({row.server, row.could_free, row.lowest_space, row.restarts, row.reboot});
        } else {
            table.row({row.server, "-", "-", "-", "-"});
            problems += fill(tr("{0}: {1}"), {row.server, row.problem});
            problems += '\n';
        }
    }
    std::string text{table.render(width)};
    if (!problems.empty()) {
        text += '\n';
        text += tr("Did not answer:");
        text += '\n';
        text += problems;
    }
    text += '\n';
    text += fleet::totals_text(fleet::add_up(results));
    return text;
}

[[nodiscard]] takt::Status run_fleet(CliContext& context, const takt::CommandArguments& arguments,
                                     const takt::CommandOutput& out) {
    fleet::FleetOptions options{};
    bool json{false};
    if (!parse(context, arguments, options, json)) {
        return takt::Status::kInvalidArgument;
    }
    options.environment = fleet::ssh_environment(platform::process_variables());
    options.cancel = context.cancel;
    if (context.terminal.output && !json) {
        context.error(fill(tr("Asking {0} servers, {1} at a time (each scans before it answers)..."),
                           {std::to_string(options.hosts.size()), std::to_string(options.parallel)}));
    }
    const std::vector<fleet::HostResult> results{fleet::run_fleet(options)};
    if (context.cancelled()) {
        context.error(tr("cancelled"));
        return takt::Status::kInterrupted;
    }
    if (json) {
        const std::string text{fleet::render_json(results)};
        if (text.empty()) {
            context.error(tr("error: the result could not be written as JSON"));
            return takt::Status::kSystemError;
        }
        out.line(text);
    } else {
        out.line(render_text(results, context.terminal.width));
    }
    if (fleet::add_up(results).failed > 0U) {
        context.set_outcome(ExitCode::kPartial);
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_fleet_commands(CliContext& context) noexcept {
    return context.commands.add(
        "fleet", tr("Runs `housewerk summary` on several servers over ssh and adds the answers up (changes nothing)"),
        usage(), [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_fleet(context, arguments, out);
        });
}

}  // namespace house::cli
