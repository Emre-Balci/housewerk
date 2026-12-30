#include "features/schedule/schedule.hpp"

#include <unistd.h>

#include <array>
#include <chrono>
#include <utility>

#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"
#include "platform/fs_delete.hpp"
#include "platform/fs_walk.hpp"
#include "platform/paths.hpp"
#include "platform/spawn.hpp"

namespace house::schedule {

using core::fill;
using core::tr;

namespace {

constexpr std::uint32_t kHours{24U};
constexpr std::uint32_t kMinutes{60U};
constexpr std::size_t kMaxUnitBytes{65536U};
constexpr mode_t kUnitMode{0644};
constexpr std::chrono::seconds kProgramTimeout{60};

[[nodiscard]] std::string two_digits(const std::uint32_t value) {
    return ((value < 10U) ? "0" : "") + std::to_string(value);
}

[[nodiscard]] std::string clock_text(const ScheduleSpec& spec) {
    return two_digits(spec.hour) + ":" + two_digits(spec.minute);
}

/// @return @p text without spaces and tabs at both ends.
[[nodiscard]] std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t'))) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && ((text.back() == ' ') || (text.back() == '\t') || (text.back() == '\r'))) {
        text.remove_suffix(1U);
    }
    return text;
}

/// @return true when @p program can be written into a unit or a crontab line as it is: absolute, and none of the
///         characters those files give a meaning to.
[[nodiscard]] bool plain_program(const std::string_view program) noexcept {
    return !program.empty() && (program.front() == '/') &&
           (program.find_first_of(" \t\n\"'\\%$;&|<>`") == std::string_view::npos);
}

[[nodiscard]] std::string command_line(const ScheduleSpec& spec, const std::string_view program) {
    std::string line{program};
    for (const std::string& argument : clean_arguments(spec)) {
        line += " " + argument;
    }
    return line;
}

[[nodiscard]] std::string marker_line(const ScheduleSpec& spec) {
    return std::string{kMarker} + " " + spec_words(spec) + "\n";
}

/// The lines of @p text, one at a time: each pass of the caller's loop takes one.
[[nodiscard]] bool next_line(const std::string_view text, std::size_t& start, std::string_view& line) noexcept {
    if (start >= text.size()) {
        return false;
    }
    const std::size_t end{std::min(text.find('\n', start), text.size())};
    line = text.substr(start, end - start);
    start = end + 1U;
    return true;
}

[[nodiscard]] std::vector<std::string> systemctl(const Setup& setup, std::vector<std::string> arguments) {
    std::vector<std::string> command{setup.systemctl};
    if (!setup.system) {
        command.emplace_back("--user");
    }
    for (std::string& argument : arguments) {
        command.push_back(std::move(argument));
    }
    return command;
}

[[nodiscard]] std::string unit_path(const Setup& setup, const std::string_view suffix) {
    return platform::join_path(setup.unit_dir, std::string{kUnitName} + std::string{suffix});
}

/// @return true when the file at @p path is missing or is one Housewerk wrote (it has the marker).
[[nodiscard]] bool ours_or_missing(const std::string& path) {
    const Expected<std::string> text{core::read_small_file(path, kMaxUnitBytes)};
    if (!text.has_value()) {
        return text.status() == takt::Status::kNotFound;
    }
    ScheduleSpec ignored{};
    return find_spec(text.value(), ignored);
}

/// Removes the file at @p path when Housewerk wrote it, through the walker (which checks it is still that file).
[[nodiscard]] takt::Status remove_ours(const std::string& path) {
    const Expected<std::string> text{core::read_small_file(path, kMaxUnitBytes)};
    if (!text.has_value()) {
        return (text.status() == takt::Status::kNotFound) ? takt::Status::kOk : text.status();
    }
    ScheduleSpec ignored{};
    if (!find_spec(text.value(), ignored)) {
        return takt::Status::kAlreadyExists;  // someone else's file of that name: left alone
    }
    const takt::Result<platform::PathIdentity> identity{platform::identify_path(path)};
    if (!identity.has_value()) {
        return identity.status();
    }
    platform::DeleteTarget target{};
    target.path = path;
    target.identity = identity.value();
    platform::DeleteStats stats{};
    const takt::Status status{platform::delete_tree(target, platform::WalkOptions{}, stats)};
    return ((status == takt::Status::kOk) && (stats.errors == 0U)) ? takt::Status::kOk : takt::Status::kSystemError;
}

[[nodiscard]] takt::Status run(const Setup& setup, const std::vector<std::string>& arguments, std::string& message,
                               const std::string& input = std::string{}) {
    std::string output{};
    const takt::Status status{setup.run ? setup.run(arguments, input, output) : takt::Status::kNotSupported};
    if (!takt::is_ok(status)) {
        message = output.empty() ? fill(tr("{0} failed"), {arguments.front()})
                                 : fill(tr("{0} failed: {1}"), {arguments.front(), trim(output)});
    }
    return status;
}

[[nodiscard]] takt::Status install_systemd(const Setup& setup, const ScheduleSpec& spec, const std::string_view program,
                                           std::string& message) {
    const std::string service{unit_path(setup, ".service")};
    const std::string timer{unit_path(setup, ".timer")};
    if (!ours_or_missing(service) || !ours_or_missing(timer)) {
        message = fill(tr("a unit named {0} exists in {1} and was not written by Housewerk: it is left alone"),
                       {kUnitName, setup.unit_dir});
        return takt::Status::kAlreadyExists;
    }
    takt::Status status{setup.system ? takt::Status::kOk : core::ensure_folder(setup.unit_dir)};
    if (takt::is_ok(status)) {
        status = core::write_file_atomically(service, service_unit(spec, program), kUnitMode);
    }
    if (takt::is_ok(status)) {
        status = core::write_file_atomically(timer, timer_unit(spec), kUnitMode);
    }
    if (!takt::is_ok(status)) {
        message = fill(tr("the units could not be written to {0}"), {setup.unit_dir});
        return status;
    }
    status = run(setup, systemctl(setup, {"daemon-reload"}), message);
    if (takt::is_ok(status)) {
        status = run(setup, systemctl(setup, {"enable", "--now", std::string{kUnitName} + ".timer"}), message);
    }
    return status;
}

[[nodiscard]] takt::Status read_crontab(const Setup& setup, std::string& crontab, std::string& message) {
    std::string output{};
    const takt::Status status{setup.run ? setup.run({setup.crontab, "-l"}, std::string{}, output)
                                        : takt::Status::kNotSupported};
    if (takt::is_ok(status)) {
        crontab = output;
    } else if (output.find("no crontab") != std::string::npos) {
        crontab.clear();  // none yet
    } else {
        message = fill(tr("crontab -l failed: {0}"), {trim(output)});
        return status;
    }
    return takt::Status::kOk;
}

}  // namespace

bool parse_time(const std::string_view text, std::uint32_t& hour, std::uint32_t& minute) noexcept {
    const bool shaped{(text.size() == 5U) && (text[2U] == ':')};
    bool digits{shaped};
    for (std::size_t index{0U}; digits && (index < text.size()); ++index) {
        digits = (index == 2U) || ((text[index] >= '0') && (text[index] <= '9'));
    }
    if (!digits) {
        return false;
    }
    const auto value{[&text](const std::size_t at) noexcept {
        return (static_cast<std::uint32_t>(text[at] - '0') * 10U) + static_cast<std::uint32_t>(text[at + 1U] - '0');
    }};
    const std::uint32_t h{value(0U)};
    const std::uint32_t m{value(3U)};
    if ((h >= kHours) || (m >= kMinutes)) {
        return false;
    }
    hour = h;
    minute = m;
    return true;
}

std::string spec_words(const ScheduleSpec& spec) {
    return std::string{(spec.frequency == Frequency::kWeekly) ? "weekly " : "daily "} + clock_text(spec) +
           (spec.developer ? " developer" : "");
}

bool parse_spec_words(const std::string_view text, ScheduleSpec& spec) {
    ScheduleSpec read{};
    std::string_view rest{trim(text)};
    if (rest.substr(0U, 6U) == "daily ") {
        read.frequency = Frequency::kDaily;
        rest.remove_prefix(6U);
    } else if (rest.substr(0U, 7U) == "weekly ") {
        read.frequency = Frequency::kWeekly;
        rest.remove_prefix(7U);
    } else {
        return false;
    }
    if (!parse_time(rest.substr(0U, 5U), read.hour, read.minute)) {
        return false;
    }
    rest = trim(rest.substr(5U));
    if (rest == "developer") {
        read.developer = true;
    } else if (!rest.empty()) {
        return false;
    } else {
        // safe items only
    }
    spec = read;
    return true;
}

bool find_spec(const std::string_view file_text, ScheduleSpec& spec) {
    std::size_t start{0U};
    std::string_view line{};
    bool found{false};
    // Each pass takes one line; the text is finite.
    while (!found && next_line(file_text, start, line)) {
        const std::size_t at{line.find(kMarker)};
        if (at != std::string_view::npos) {
            found = parse_spec_words(line.substr(at + kMarker.size()), spec);
        }
    }
    return found;
}

std::string describe(const ScheduleSpec& spec) {
    std::string_view pattern{};
    if (spec.frequency == Frequency::kWeekly) {
        pattern = spec.developer ? tr("every Sunday at {0}: the ticked safe and developer items")
                                 : tr("every Sunday at {0}: the ticked safe items");
    } else {
        pattern = spec.developer ? tr("every day at {0}: the ticked safe and developer items")
                                 : tr("every day at {0}: the ticked safe items");
    }
    return fill(pattern, {clock_text(spec)});
}

std::vector<std::string> clean_arguments(const ScheduleSpec& spec) {
    return {"clean", "--scheduled", "--ticked", spec.developer ? "--group=safe,developer" : "--group=safe"};
}

std::string service_unit(const ScheduleSpec& spec, const std::string_view program) {
    return marker_line(spec) +
           "# Written by `housewerk schedule set`; `housewerk schedule remove` removes it.\n"
           "[Unit]\n"
           "Description=Housewerk: scheduled clean of the ticked items\n"
           "Documentation=man:housewerk(1)\n"
           "ConditionACPower=true\n"
           "\n"
           "[Service]\n"
           "Type=oneshot\n"
           "ExecStart=" +
           command_line(spec, program) +
           "\n"
           "Nice=19\n"
           "IOSchedulingClass=idle\n"
           "TimeoutStartSec=2h\n";
}

std::string timer_unit(const ScheduleSpec& spec) {
    return marker_line(spec) +
           "[Unit]\n"
           "Description=Housewerk: scheduled clean (" +
           spec_words(spec) +
           ")\n"
           "\n"
           "[Timer]\n"
           "OnCalendar=" +
           ((spec.frequency == Frequency::kWeekly) ? "Sun " : "") + "*-*-* " + clock_text(spec) +
           ":00\n"
           "Persistent=true\n"
           "RandomizedDelaySec=15min\n"
           "\n"
           "[Install]\n"
           "WantedBy=timers.target\n";
}

std::string cron_line(const ScheduleSpec& spec, const std::string_view program) {
    return std::to_string(spec.minute) + " " + std::to_string(spec.hour) + " * * " +
           ((spec.frequency == Frequency::kWeekly) ? "0" : "*") + " " + command_line(spec, program) +
           " >/dev/null 2>&1 " + std::string{kMarker} + " " + spec_words(spec);
}

std::string replace_cron_line(const std::string_view crontab, const std::string_view line) {
    std::string out{};
    std::size_t start{0U};
    std::string_view current{};
    // Each pass copies or drops one line.
    while (next_line(crontab, start, current)) {
        if (current.find(kMarker) == std::string_view::npos) {
            out += std::string{current} + "\n";
        }
    }
    if (!line.empty()) {
        out += std::string{line} + "\n";
    }
    return out;
}

Setup detect_setup() {
    Setup setup{};
    setup.system = ::geteuid() == 0U;
    setup.via = platform::identify_path("/run/systemd/system").has_value() ? Via::kSystemd : Via::kCron;
    const platform::Variables variables{platform::process_variables()};
    if (setup.system) {
        setup.unit_dir = "/etc/systemd/system";
    } else {
        const auto config{variables.find("XDG_CONFIG_HOME")};
        const auto home{variables.find("HOME")};
        std::string base{};
        if ((config != variables.end()) && !config->second.empty() && (config->second.front() == '/')) {
            base = config->second;
        } else if ((home != variables.end()) && !home->second.empty()) {
            base = home->second + "/.config";
        } else {
            // No home: nowhere to write; install() then fails with a clear message.
        }
        const Expected<std::string> normalized{platform::normalize_path(base + "/systemd/user")};
        setup.unit_dir = normalized.has_value() ? normalized.value() : std::string{};
    }
    const Expected<std::string> systemctl_path{platform::find_program("systemctl")};
    setup.systemctl = systemctl_path.has_value() ? systemctl_path.value() : std::string{};
    const Expected<std::string> crontab_path{platform::find_program("crontab")};
    setup.crontab = crontab_path.has_value() ? crontab_path.value() : std::string{};
    const platform::Variables environment{platform::sanitized_environment(
        variables, {"HOME", "USER", "LOGNAME", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS"})};
    setup.run = [environment](const std::vector<std::string>& arguments, const std::string& input,
                              std::string& output) {
        platform::SpawnOptions options{};
        options.arguments = arguments;
        options.environment = environment;
        options.input = input;
        options.timeout = kProgramTimeout;
        platform::SpawnResult result{};
        const takt::Status status{platform::run_program(options, result)};
        const bool use_errors{!result.succeeded() && !result.errors.empty()};
        output = use_errors ? result.errors : result.output;
        if (!takt::is_ok(status)) {
            return status;
        }
        return result.succeeded() ? takt::Status::kOk : takt::Status::kSystemError;
    };
    return setup;
}

takt::Status install(const Setup& setup, const ScheduleSpec& spec, const std::string_view program,
                     std::string& message) {
    if (!plain_program(program)) {
        message = fill(tr("the program path \"{0}\" cannot be written into a timer as it is"), {program});
        return takt::Status::kInvalidArgument;
    }
    if ((spec.hour >= kHours) || (spec.minute >= kMinutes)) {
        message = std::string{tr("the time must be HH:MM, from 00:00 to 23:59")};
        return takt::Status::kInvalidArgument;
    }
    if (setup.via == Via::kSystemd) {
        if (setup.systemctl.empty() || setup.unit_dir.empty()) {
            message = std::string{setup.systemctl.empty() ? tr("systemctl is not installed")
                                                          : tr("there is no home folder for the unit")};
            return takt::Status::kNotFound;
        }
        return install_systemd(setup, spec, program, message);
    }
    if (setup.crontab.empty()) {
        message = std::string{tr("neither systemd nor crontab is available")};
        return takt::Status::kNotFound;
    }
    std::string crontab{};
    takt::Status status{read_crontab(setup, crontab, message)};
    if (takt::is_ok(status)) {
        status = run(setup, {setup.crontab, "-"}, message, replace_cron_line(crontab, cron_line(spec, program)));
    }
    return status;
}

takt::Status remove(const Setup& setup, std::string& message) {
    if (setup.via == Via::kCron) {
        if (setup.crontab.empty()) {
            return takt::Status::kOk;  // no crontab, no line of ours
        }
        std::string crontab{};
        takt::Status status{read_crontab(setup, crontab, message)};
        if (takt::is_ok(status) && (crontab.find(kMarker) != std::string::npos)) {
            status = run(setup, {setup.crontab, "-"}, message, replace_cron_line(crontab, std::string_view{}));
        }
        return status;
    }
    if (!setup.systemctl.empty()) {
        std::string ignored{};
        // Not enabled, or not loaded: nothing to disable, which is fine.
        static_cast<void>(
            run(setup, systemctl(setup, {"disable", "--now", std::string{kUnitName} + ".timer"}), ignored));
    }
    takt::Status status{remove_ours(unit_path(setup, ".timer"))};
    if (takt::is_ok(status)) {
        status = remove_ours(unit_path(setup, ".service"));
    }
    if (status == takt::Status::kAlreadyExists) {
        message = fill(tr("a unit named {0} in {1} was not written by Housewerk: it is left alone"),
                       {kUnitName, setup.unit_dir});
        return status;
    }
    if (takt::is_ok(status) && !setup.systemctl.empty()) {
        std::string ignored{};
        static_cast<void>(run(setup, systemctl(setup, {"daemon-reload"}), ignored));
    }
    if (!takt::is_ok(status)) {
        message = fill(tr("the units in {0} could not be removed"), {setup.unit_dir});
    }
    return status;
}

namespace {

ScheduleState read_cron_state(const Setup& setup) {
    ScheduleState state{};
    std::string crontab{};
    std::string message{};
    if (!setup.crontab.empty() && takt::is_ok(read_crontab(setup, crontab, message))) {
        state.installed = find_spec(crontab, state.spec);
        std::size_t start{0U};
        std::string_view line{};
        while (state.installed && state.detail.empty() && next_line(crontab, start, line)) {
            if (line.find(kMarker) != std::string_view::npos) {
                state.detail = fill(tr("crontab: {0}"), {line});
            }
        }
    }
    return state;
}

}  // namespace

ScheduleState read_state(const Setup& setup) {
    if (setup.via == Via::kCron) {
        return read_cron_state(setup);
    }
    ScheduleState state{};
    const Expected<std::string> timer{core::read_small_file(unit_path(setup, ".timer"), kMaxUnitBytes)};
    state.installed = timer.has_value() && find_spec(timer.value(), state.spec);
    if (state.installed && !setup.systemctl.empty() && setup.run) {
        std::string output{};
        const takt::Status shown{
            setup.run(systemctl(setup, {"show", std::string{kUnitName} + ".timer", "--property=ActiveState",
                                        "--property=NextElapseUSecRealtime"}),
                      std::string{}, output)};
        std::size_t start{0U};
        std::string_view line{};
        std::string active{};
        std::string next{};
        while (takt::is_ok(shown) && next_line(output, start, line)) {
            if (line.substr(0U, 12U) == "ActiveState=") {
                active = std::string{trim(line.substr(12U))};
            } else if (line.substr(0U, 23U) == "NextElapseUSecRealtime=") {
                next = std::string{trim(line.substr(23U))};
            } else {
                // another property
            }
        }
        const std::string state_word{active.empty() ? std::string{tr("state unknown")} : active};
        state.detail = next.empty() ? fill(tr("timer {0}"), {state_word})
                                    : fill(tr("timer {0}, next run {1}"), {state_word, next});
    }
    return state;
}

}  // namespace house::schedule
