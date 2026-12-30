// `housewerk schedule [show] | set [--weekly] [--at=HH:MM] [--developer] | remove`: the timer that cleans the ticked
// items without anyone there (docs/FEATURES.md, 5).

#include <string>

#include "cli/cli_context.hpp"
#include "core/text.hpp"
#include "features/schedule/schedule.hpp"
#include "features/schedule/schedule_cli.hpp"
#include "platform/spawn.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] std::string_view usage_text() noexcept {
    return tr("[show] | set [--weekly] [--at=HH:MM] [--developer] | remove");
}

[[nodiscard]] std::string where(const schedule::Setup& setup) {
    if (setup.via == schedule::Via::kCron) {
        return std::string{tr("a crontab line")};
    }
    return std::string{setup.system ? tr("a systemd system timer") : tr("a systemd user timer")};
}

[[nodiscard]] takt::Status show(const schedule::Setup& setup, const takt::CommandOutput& out) {
    const schedule::ScheduleState state{schedule::read_state(setup)};
    if (!state.installed) {
        out.line(tr("No scheduled clean. `housewerk schedule set` adds one (daily at 03:30, the ticked safe items)."));
        return takt::Status::kOk;
    }
    out.line(fill(tr("Scheduled: {0}, by {1}."), {schedule::describe(state.spec), where(setup)}));
    if (!state.detail.empty()) {
        out.line(state.detail);
    }
    if (setup.system) {
        out.line(
            tr("As root, the policy's unattended groups and items limit what it cleans (/etc/housewerk/policy.json)."));
    }
    return takt::Status::kOk;
}

/// Reads `set`'s options after the word "set". @return false with the reason in @p error.
[[nodiscard]] bool read_set_options(const takt::CommandArguments& arguments, schedule::ScheduleSpec& spec,
                                    std::string& error) {
    std::size_t known{0U};
    if (arguments.has_flag("weekly")) {
        spec.frequency = schedule::Frequency::kWeekly;
        ++known;
    }
    if (arguments.has_flag("developer")) {
        spec.developer = true;
        ++known;
    }
    const takt::Result<std::string_view> at{arguments.option("at")};
    if (at.has_value()) {
        ++known;
        if (!schedule::parse_time(at.value(), spec.hour, spec.minute)) {
            error = std::string{tr("--at needs a time from 00:00 to 23:59")};
            return false;
        }
    }
    const std::size_t options{arguments.tokens().size() - arguments.positional_count()};
    if ((known != options) || (arguments.positional_count() != 1U)) {
        error = fill(tr("schedule takes {0}"), {usage_text()});
        return false;
    }
    return true;
}

[[nodiscard]] takt::Status set(const CliContext& context, const takt::CommandArguments& arguments,
                               const schedule::Setup& setup, const takt::CommandOutput& out) {
    schedule::ScheduleSpec spec{};
    std::string error{};
    if (!read_set_options(arguments, spec, error)) {
        context.error(fill(tr("error: {0}"), {error}));
        return takt::Status::kInvalidArgument;
    }
    const Expected<std::string> self{platform::self_executable()};
    if (!self.has_value()) {
        context.error(tr("error: schedule: this program's own path cannot be found"));
        return takt::Status::kSystemError;
    }
    std::string message{};
    const takt::Status status{schedule::install(setup, spec, self.value(), message)};
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: schedule: {0}"), {message}));
        return status;
    }
    out.line(fill(tr("Scheduled: {0}, by {1}."), {schedule::describe(spec), where(setup)}));
    out.line(fill(tr("It runs `{0} clean --scheduled ...`: only on AC power, at idle priority, for at most two hours, "
                     "and the history records each run."),
                  {self.value()}));
    if (!setup.system && (setup.via == schedule::Via::kSystemd)) {
        out.line(
            tr("A user timer runs while you are logged in; `loginctl enable-linger` lets it run without a session."));
    }
    if (setup.via == schedule::Via::kCron) {
        out.line(tr("Without systemd there is no AC power check: it runs on battery too."));
    }
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status run_schedule(const CliContext& context, const takt::CommandArguments& arguments,
                                        const takt::CommandOutput& out) {
    const std::string action{(arguments.positional_count() > 0U) ? std::string{arguments.positional(0U).value_or("")}
                                                                 : std::string{"show"}};
    const schedule::Setup setup{schedule::detect_setup()};
    if (action == "set") {
        return set(context, arguments, setup, out);
    }
    if ((arguments.tokens().size() > 1U) || ((action != "show") && (action != "remove"))) {
        context.error(fill(tr("error: schedule takes {0}"), {usage_text()}));
        return takt::Status::kInvalidArgument;
    }
    if (action == "show") {
        return show(setup, out);
    }
    std::string message{};
    const takt::Status status{schedule::remove(setup, message)};
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: schedule: {0}"), {message}));
        return status;
    }
    out.line(tr("No scheduled clean any more."));
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_schedule_commands(CliContext& context) noexcept {
    return context.commands.add(
        "schedule", tr("Shows, sets or removes the scheduled clean of the ticked items"), usage_text(),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_schedule(context, arguments, out);
        });
}

}  // namespace house::cli
