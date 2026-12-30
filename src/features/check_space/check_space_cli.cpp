// `housewerk check-space [--threshold-percent=N | --threshold-gb=N] [--mount=/] [--notify=auto|desktop|log|none]
// [--exec=PROGRAM] [--json]`: is there enough free space on a file system? Exit code 0 when there is, 1 when it is low
// (or could not be measured), 2 for a bad option. Reads only; the notification and the hook run only when low.
// `housewerk check-space --nagios [--warning=N | --warning-gb=N] [--critical=N | --critical-gb=N] [--mount=/]`: the
// same measure for a monitoring system, as a Nagios plugin: one status line with performance data, and exit code 0 OK,
// 1 WARNING, 2 CRITICAL, 3 UNKNOWN (also for a bad option).

#include <chrono>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cli/cli_context.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"
#include "features/check_space/check_space.hpp"
#include "features/check_space/check_space_cli.hpp"
#include "platform/environment.hpp"
#include "platform/mounts.hpp"
#include "platform/paths.hpp"
#include "platform/spawn.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::chrono::milliseconds kNotifyTimeout{std::chrono::seconds{15}};
constexpr std::chrono::milliseconds kHookTimeout{std::chrono::minutes{2}};
[[nodiscard]] std::string_view usage_text() noexcept {
    return tr(
        "error: check-space takes [--threshold-percent=1..99 | --threshold-gb=N] [--mount=/ABSOLUTE/PATH] "
        "[--notify=auto|desktop|log|none] [--exec=/ABSOLUTE/PROGRAM] [--json], or --nagios [--warning=1..99 | "
        "--warning-gb=N] [--critical=1..99 | --critical-gb=N] [--mount=/ABSOLUTE/PATH]");
}

struct CheckArguments final {
    check_space::Threshold threshold{};
    std::string mount{"/"};
    check_space::NotifyMode notify{check_space::NotifyMode::kAuto};
    std::string hook;  ///< absolute path of the program, empty for none
    bool json{false};
    bool nagios{false};  ///< --nagios: one status line and the exit codes of the Nagios plugin guidelines
    check_space::NagiosLimits limits{};
    std::string problem;  ///< why the options were refused (written by bad_usage)
};

[[nodiscard]] takt::Status bad_usage(CheckArguments& parsed, const std::string_view text) {
    parsed.problem = std::string{text};
    return takt::Status::kInvalidArgument;
}

[[nodiscard]] takt::Status parse_mount(CheckArguments& parsed, const std::string_view text) {
    const Expected<std::string> normalized{platform::normalize_path(std::string{text})};
    if (text.empty() || (text.front() != '/') || !normalized.has_value()) {
        return bad_usage(parsed, tr("error: check-space: --mount is an absolute path without \"..\""));
    }
    parsed.mount = normalized.value();
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status parse_hook(CheckArguments& parsed, const std::string_view text) {
    const Expected<std::string> program{(!text.empty() && (text.front() == '/'))
                                            ? platform::find_program(text)
                                            : Expected<std::string>::failure(takt::Status::kInvalidArgument)};
    if (!program.has_value()) {
        return bad_usage(parsed, tr("error: check-space: --exec is the absolute path of an executable program"));
    }
    parsed.hook = program.value();
    return takt::Status::kOk;
}

/// One Nagios limit: --<name>=1..99 (percent free) or --<name>-gb=N (gigabytes free), not both.
[[nodiscard]] takt::Status parse_limit(CheckArguments& parsed, const takt::Result<std::string_view>& percent,
                                       const takt::Result<std::string_view>& gigabytes, check_space::Threshold& limit) {
    if (percent.has_value() && gigabytes.has_value()) {
        return bad_usage(parsed, usage_text());
    }
    if (percent.has_value()) {
        limit.is_percent = true;
        if (!takt::is_ok(check_space::parse_percent(percent.value(), limit.percent))) {
            return bad_usage(parsed, tr("error: check-space: --warning and --critical are whole numbers from 1 to 99"));
        }
    }
    if (gigabytes.has_value()) {
        limit.is_percent = false;
        if (!takt::is_ok(check_space::parse_gigabytes(gigabytes.value(), limit.bytes))) {
            return bad_usage(parsed, tr("error: check-space: --warning-gb and --critical-gb are whole numbers of "
                                        "gigabytes (1024^3 bytes), from 1 to 1048576"));
        }
    }
    return takt::Status::kOk;
}

/// The options of --nagios: the two limits and the mount; nothing that notifies or prints something else.
[[nodiscard]] takt::Status parse_nagios(const takt::CommandArguments& arguments, CheckArguments& parsed) {
    const takt::Result<std::string_view> warning{arguments.option("warning")};
    const takt::Result<std::string_view> warning_gb{arguments.option("warning-gb")};
    const takt::Result<std::string_view> critical{arguments.option("critical")};
    const takt::Result<std::string_view> critical_gb{arguments.option("critical-gb")};
    const takt::Result<std::string_view> mount{arguments.option("mount")};
    const std::size_t known{1U + (warning.has_value() ? 1U : 0U) + (warning_gb.has_value() ? 1U : 0U) +
                            (critical.has_value() ? 1U : 0U) + (critical_gb.has_value() ? 1U : 0U) +
                            (mount.has_value() ? 1U : 0U)};
    const std::size_t options{arguments.tokens().size() - arguments.positional_count()};
    if ((known != options) || (arguments.positional_count() != 0U)) {
        return bad_usage(parsed, tr("error: check-space: --nagios takes only [--warning=1..99 | --warning-gb=N] "
                                    "[--critical=1..99 | --critical-gb=N] [--mount=/ABSOLUTE/PATH]"));
    }
    takt::Status status{parse_limit(parsed, warning, warning_gb, parsed.limits.warning)};
    if (takt::is_ok(status)) {
        status = parse_limit(parsed, critical, critical_gb, parsed.limits.critical);
    }
    if (takt::is_ok(status) && !check_space::limits_in_order(parsed.limits)) {
        status = bad_usage(parsed, tr("error: check-space: the critical limit is above the warning limit (critical "
                                      "is the lower free space)"));
    }
    if (takt::is_ok(status) && mount.has_value()) {
        status = parse_mount(parsed, mount.value());
    }
    return status;
}

[[nodiscard]] takt::Status parse(const CliContext& context, const takt::CommandArguments& arguments,
                                 CheckArguments& parsed) {
    parsed.nagios = arguments.has_flag("nagios");
    if (parsed.nagios) {
        return parse_nagios(arguments, parsed);
    }
    std::size_t known{0U};
    const takt::Result<std::string_view> percent{arguments.option("threshold-percent")};
    const takt::Result<std::string_view> gigabytes{arguments.option("threshold-gb")};
    const takt::Result<std::string_view> mount{arguments.option("mount")};
    const takt::Result<std::string_view> notify{arguments.option("notify")};
    const takt::Result<std::string_view> hook{arguments.option("exec")};
    parsed.json = arguments.has_flag("json");
    known += (percent.has_value() ? 1U : 0U) + (gigabytes.has_value() ? 1U : 0U) + (mount.has_value() ? 1U : 0U) +
             (notify.has_value() ? 1U : 0U) + (hook.has_value() ? 1U : 0U) + (parsed.json ? 1U : 0U);
    const std::size_t options{arguments.tokens().size() - arguments.positional_count()};
    if ((known != options) || (arguments.positional_count() != 0U) || (percent.has_value() && gigabytes.has_value())) {
        return bad_usage(parsed, usage_text());
    }
    if (percent.has_value() && !takt::is_ok(check_space::parse_percent(percent.value(), parsed.threshold.percent))) {
        return bad_usage(parsed, tr("error: check-space: --threshold-percent is a whole number from 1 to 99"));
    }
    if (gigabytes.has_value()) {
        parsed.threshold.is_percent = false;
        if (!takt::is_ok(check_space::parse_gigabytes(gigabytes.value(), parsed.threshold.bytes))) {
            return bad_usage(parsed, tr("error: check-space: --threshold-gb is a whole number of gigabytes (1024^3 "
                                        "bytes), from 1 to 1048576"));
        }
    }
    if (notify.has_value() && !takt::is_ok(check_space::parse_notify_mode(notify.value(), parsed.notify))) {
        return bad_usage(parsed, tr("error: check-space: --notify is auto, desktop, log or none"));
    }
    if (context.light && (parsed.notify == check_space::NotifyMode::kDesktop)) {
        return bad_usage(parsed,
                         tr("error: check-space: --notify=desktop is not available in housewerk-light; use log, "
                            "or --exec with your own program"));
    }
    if (mount.has_value()) {
        const takt::Status checked{parse_mount(parsed, mount.value())};
        if (!takt::is_ok(checked)) {
            return checked;
        }
    }
    if (hook.has_value()) {
        return parse_hook(parsed, hook.value());
    }
    return takt::Status::kOk;
}

/// @return the mount point of the file system holding @p path, or @p path when mountinfo cannot say.
[[nodiscard]] std::string mount_point_of(const std::string& path) {
    const Expected<std::vector<platform::Mount>> mounts{platform::read_mounts(platform::SystemRoots{})};
    if (mounts.has_value()) {
        const platform::Mount* const found{platform::mount_of(mounts.value(), path)};
        if (found != nullptr) {
            return found->mount_point;
        }
    }
    return path;
}

[[nodiscard]] std::string program_or_empty(const std::string_view name) {
    const Expected<std::string> program{platform::find_program(name)};
    return program.has_value() ? program.value() : std::string{};
}

/// Notifies and runs the hook for a low reading.
[[nodiscard]] std::vector<check_space::ActionResult> act(const CliContext& context, const CheckArguments& parsed,
                                                         const check_space::Reading& reading,
                                                         const check_space::Verdict& verdict) {
    const platform::Variables variables{platform::process_variables()};
    const platform::Variables desktop_environment{platform::sanitized_environment(
        variables, {"HOME", "DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS"})};
    const platform::Variables hook_environment{platform::sanitized_environment(variables, {"HOME", "USER", "LOGNAME"})};
    const std::string notify_send{program_or_empty("notify-send")};
    const check_space::NotifyMode mode{
        check_space::effective_mode(parsed.notify, check_space::has_desktop_session(variables), !notify_send.empty())};
    std::vector<check_space::Command> commands{};
    std::vector<check_space::ActionResult> results{};
    if (mode == check_space::NotifyMode::kDesktop) {
        if (notify_send.empty()) {
            results.push_back({"desktop notification", false, std::string{tr("notify-send is not installed")}});
        } else {
            commands.push_back(check_space::desktop_command(notify_send, verdict, desktop_environment));
        }
    } else if (mode == check_space::NotifyMode::kLog) {
        const std::string logger{program_or_empty("logger")};
        if (logger.empty()) {
            results.push_back({"log entry", false, std::string{tr("logger is not installed")}});
        } else {
            commands.push_back(check_space::log_command(logger, verdict));
        }
    } else {
        // none
    }
    // Two runners: a notification is quick, a hook may take a while.
    std::vector<check_space::ActionResult> ran{
        check_space::run_commands(commands, check_space::spawn_runner(kNotifyTimeout, context.cancel))};
    results.insert(results.end(), ran.begin(), ran.end());
    if (!parsed.hook.empty()) {
        const std::vector<check_space::Command> hook{
            check_space::hook_command(parsed.hook, reading, verdict, hook_environment)};
        ran = check_space::run_commands(hook, check_space::spawn_runner(kHookTimeout, context.cancel));
        results.insert(results.end(), ran.begin(), ran.end());
    }
    return results;
}

[[nodiscard]] std::string render_json(const check_space::Reading& reading, const check_space::Verdict& verdict,
                                      const CheckArguments& parsed,
                                      const std::vector<check_space::ActionResult>& actions) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("mount");
        writer.string(reading.mount);
        writer.key("total_bytes");
        writer.unsigned_number(reading.total);
        writer.key("free_bytes");
        writer.unsigned_number(reading.available);
        writer.key("free_percent");
        writer.string(check_space::percent_text(verdict.permille));
        writer.key("threshold");
        writer.string(parsed.threshold.is_percent ? std::to_string(parsed.threshold.percent) + "%"
                                                  : std::to_string(parsed.threshold.bytes) + " bytes");
        writer.key("low");
        writer.boolean(verdict.low);
        writer.key("message");
        writer.string(verdict.message);
        writer.key("actions");
        writer.begin_array();
        for (const check_space::ActionResult& action : actions) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("what");
            writer.string(action.what);
            writer.key("ok");
            writer.boolean(action.ok);
            writer.key("detail");
            writer.string(action.detail);
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    });
}

/// `check-space --nagios`: one status line on stdout and the exit code of its state (0 OK, 1 WARNING, 2 CRITICAL,
/// 3 UNKNOWN). Reads only: no notification, no hook.
[[nodiscard]] takt::Status run_nagios(CliContext& context, const CheckArguments& parsed,
                                      const takt::CommandOutput& out) {
    const takt::Result<platform::Space> space{platform::space_of(parsed.mount)};
    check_space::NagiosReport report{};
    if (space.has_value()) {
        check_space::Reading reading{};
        reading.mount = mount_point_of(parsed.mount);
        reading.total = space.value().total;
        reading.available = space.value().available;
        report = check_space::nagios_report(reading, parsed.limits);
    } else {
        report = check_space::nagios_unknown("the space of " + parsed.mount + " cannot be read (" +
                                             std::string{takt::to_string(space.status())} + ")");
    }
    out.line(report.line);
    switch (report.state) {
        case check_space::NagiosState::kOk:
            break;
        case check_space::NagiosState::kWarning:
            context.set_outcome(ExitCode::kPartial);
            break;
        case check_space::NagiosState::kCritical:
            context.set_outcome(ExitCode::kCheckCritical);
            break;
        case check_space::NagiosState::kUnknown:
        default:
            context.set_outcome(ExitCode::kCheckUnknown);
            break;
    }
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status run_check_space(CliContext& context, const takt::CommandArguments& arguments,
                                           const takt::CommandOutput& out) {
    CheckArguments parsed{};
    const takt::Status status{parse(context, arguments, parsed)};
    if (!takt::is_ok(status)) {
        if (parsed.nagios) {
            // A monitoring system reads stdout and the exit code: UNKNOWN (3), with the reason.
            out.line(check_space::nagios_unknown(parsed.problem).line);
            context.set_outcome(ExitCode::kCheckUnknown);
            return takt::Status::kOk;
        }
        context.error(parsed.problem);
        return status;
    }
    if (parsed.nagios) {
        return run_nagios(context, parsed, out);
    }
    const takt::Result<platform::Space> space{platform::space_of(parsed.mount)};
    if (!space.has_value()) {
        context.error(fill(tr("error: check-space: the space of {0} cannot be read"), {parsed.mount}));
        return (space.status() == takt::Status::kNotFound) ? takt::Status::kInvalidArgument : space.status();
    }
    check_space::Reading reading{};
    reading.mount = mount_point_of(parsed.mount);
    reading.total = space.value().total;
    reading.available = space.value().available;
    if (reading.total == 0U) {
        context.error(fill(tr("error: check-space: {0} has no size to measure (a file system without blocks, such as "
                              "/proc)"),
                           {parsed.mount}));
        context.set_outcome(ExitCode::kPartial);
        return takt::Status::kOk;
    }
    const check_space::Verdict verdict{check_space::decide(reading, parsed.threshold)};
    std::vector<check_space::ActionResult> actions{};
    if (verdict.low) {
        actions = act(context, parsed, reading, verdict);
        for (const check_space::ActionResult& action : actions) {
            if (!action.ok) {
                context.error(fill(tr("warning: check-space: the {0} failed: {1}"), {action.what, action.detail}));
            }
        }
        context.set_outcome(ExitCode::kPartial);
    }
    if (parsed.json) {
        out.line(render_json(reading, verdict, parsed, actions));
    } else {
        out.line(fill(verdict.low ? tr("WARNING: {0}") : tr("OK: {0}"), {verdict.message}));
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_check_space_commands(CliContext& context) noexcept {
    return context.commands.add(
        "check-space", tr("Checks that a file system has enough free space (exit code 1 when it is low)"),
        tr("[--threshold-percent=N | --threshold-gb=N] [--mount=/] [--notify=auto|desktop|log|none] [--exec=PROGRAM] "
           "[--json] | --nagios [--warning=N | --warning-gb=N] [--critical=N | --critical-gb=N] [--mount=/]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_check_space(context, arguments, out);
        });
}

}  // namespace house::cli
