// `housewerk check-restart [--json | --nagios]` (docs/FEATURES.md, 9, item 5): what needs a restart or a reboot after
// upgrades. It only reads; the commands it prints are for the person to run.

#include "features/restart/restart_cli.hpp"

#include <unistd.h>

#include <string>

#include "core/text.hpp"
#include "features/restart/restart.hpp"
#include "features/restart/restart_format.hpp"
#include "platform/system_roots.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] ExitCode exit_code_of(const restart::NagiosState state) noexcept {
    ExitCode code{ExitCode::kCheckUnknown};
    if (state == restart::NagiosState::kOk) {
        code = ExitCode::kOk;
    } else if (state == restart::NagiosState::kWarning) {
        code = ExitCode::kPartial;
    } else if (state == restart::NagiosState::kCritical) {
        code = ExitCode::kCheckCritical;
    } else {
        code = ExitCode::kCheckUnknown;
    }
    return code;
}

[[nodiscard]] takt::Status run_check_restart(CliContext& context, const takt::CommandArguments& arguments,
                                             const takt::CommandOutput& out) {
    const bool json{arguments.has_flag("json")};
    const bool nagios{arguments.has_flag("nagios")};
    const std::size_t known{(json ? 1U : 0U) + (nagios ? 1U : 0U)};
    if ((known != arguments.tokens().size()) || (json && nagios)) {
        if (nagios) {
            // A monitoring system reads stdout and the exit code: UNKNOWN (3), with the reason.
            out.line("RESTART UNKNOWN - check-restart takes [--json | --nagios]");
            context.set_outcome(ExitCode::kCheckUnknown);
            return takt::Status::kOk;
        }
        context.error(std::string{tr("error: check-restart takes [--json | --nagios]")});
        return takt::Status::kInvalidArgument;
    }
    const restart::Report report{restart::check(platform::SystemRoots{}, ::geteuid() == 0U, ::getpid())};
    if (nagios) {
        const restart::NagiosReport line{restart::nagios_report(report)};
        out.line(line.line);
        context.set_outcome(exit_code_of(line.state));
        return takt::Status::kOk;
    }
    out.line(json ? restart::render_json(report) : restart::render_text(report));
    if (!json && (report.unreadable > 0U) && (::geteuid() != 0U)) {
        context.want_root(
            fill(tr("{0} processes of other users could not be read."), {std::to_string(report.unreadable)}));
    }
    if (report.anything()) {
        context.set_outcome(ExitCode::kPartial);
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_restart_commands(CliContext& context) noexcept {
    return context.commands.add(
        "check-restart",
        tr("Shows what needs a restart after upgrades: services and programs running replaced code, and reboots"),
        tr("[--json | --nagios]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_check_restart(context, arguments, out);
        });
}

}  // namespace house::cli
