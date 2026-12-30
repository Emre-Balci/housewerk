#include "features/check_space/check_space.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "core/format.hpp"
#include "core/text.hpp"
#include "platform/spawn.hpp"

namespace house::check_space {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kMaxDigits{19U};
constexpr std::uint64_t kPermille{1000U};
constexpr std::uint64_t kHundred{100U};
/// Above this the products below could overflow; both numbers are shifted down together first.
constexpr std::uint64_t kSafeTotal{std::uint64_t{1U} << 56U};

/// @return kOk and the decimal number in @p text (digits only, no sign, no blanks, at most 19 of them).
[[nodiscard]] takt::Status parse_digits(const std::string_view text, std::uint64_t& value) noexcept {
    if (text.empty() || (text.size() > kMaxDigits)) {
        return takt::Status::kInvalidArgument;
    }
    std::uint64_t number{0U};
    for (const char letter : text) {
        if ((letter < '0') || (letter > '9')) {
            return takt::Status::kInvalidArgument;
        }
        number = (number * 10U) + static_cast<std::uint64_t>(letter - '0');
    }
    value = number;
    return takt::Status::kOk;
}

/// @return available * 1000 / total, rounded down, 1000 at most.
[[nodiscard]] std::uint32_t permille_of(std::uint64_t available, std::uint64_t total) noexcept {
    if (total == 0U) {
        return 0U;
    }
    available = std::min(available, total);
    while (total > kSafeTotal) {
        total >>= 1U;
        available >>= 1U;
    }
    if (total == 0U) {
        return 0U;
    }
    return static_cast<std::uint32_t>((available * kPermille) / total);
}

[[nodiscard]] bool is_below(const Reading& reading, const Threshold& threshold) noexcept {
    if (!threshold.is_percent) {
        return reading.available < threshold.bytes;
    }
    std::uint64_t available{std::min(reading.available, reading.total)};
    std::uint64_t total{reading.total};
    while (total > kSafeTotal) {
        total >>= 1U;
        available >>= 1U;
    }
    return (available * kHundred) < (static_cast<std::uint64_t>(threshold.percent) * total);
}

[[nodiscard]] std::string limit_text(const Threshold& threshold) {
    return threshold.is_percent ? fill(tr("{0}% of the file system"), {std::to_string(threshold.percent)})
                                : core::format_bytes(threshold.bytes);
}

}  // namespace

takt::Status parse_percent(const std::string_view text, std::uint32_t& percent) noexcept {
    std::uint64_t value{0U};
    if (!takt::is_ok(parse_digits(text, value)) || (value < 1U) || (value > kMaxPercent)) {
        return takt::Status::kInvalidArgument;
    }
    percent = static_cast<std::uint32_t>(value);
    return takt::Status::kOk;
}

takt::Status parse_gigabytes(const std::string_view text, std::uint64_t& bytes) noexcept {
    std::uint64_t value{0U};
    if (!takt::is_ok(parse_digits(text, value)) || (value < 1U) || (value > kMaxGigabytes)) {
        return takt::Status::kInvalidArgument;
    }
    bytes = value * kBytesPerGigabyte;
    return takt::Status::kOk;
}

takt::Status parse_notify_mode(const std::string_view text, NotifyMode& mode) noexcept {
    takt::Status status{takt::Status::kOk};
    if (text == "auto") {
        mode = NotifyMode::kAuto;
    } else if (text == "desktop") {
        mode = NotifyMode::kDesktop;
    } else if (text == "log") {
        mode = NotifyMode::kLog;
    } else if (text == "none") {
        mode = NotifyMode::kNone;
    } else {
        status = takt::Status::kInvalidArgument;
    }
    return status;
}

std::string_view to_string(const NotifyMode mode) noexcept {
    std::string_view name{"none"};
    switch (mode) {
        case NotifyMode::kAuto:
            name = "auto";
            break;
        case NotifyMode::kDesktop:
            name = "desktop";
            break;
        case NotifyMode::kLog:
            name = "log";
            break;
        case NotifyMode::kNone:
        default:
            break;
    }
    return name;
}

std::string percent_text(const std::uint32_t permille) {
    return std::to_string(permille / 10U) + "." + std::to_string(permille % 10U);
}

namespace {

/// @return the bytes that @p threshold means on a file system of @p total bytes.
[[nodiscard]] std::uint64_t limit_bytes(const Threshold& threshold, const std::uint64_t total) noexcept {
    if (!threshold.is_percent) {
        return threshold.bytes;
    }
    // total * percent / 100 without overflow: percent is at most 99.
    const std::uint64_t percent{threshold.percent};
    return ((total / kHundred) * percent) + (((total % kHundred) * percent) / kHundred);
}

/// @return the share of the file system @p threshold means, as "x.y".
[[nodiscard]] std::string limit_percent(const Threshold& threshold, const std::uint64_t total) {
    return threshold.is_percent ? std::to_string(threshold.percent) : percent_text(permille_of(threshold.bytes, total));
}

[[nodiscard]] std::string_view state_word(const NagiosState state) noexcept {
    std::string_view word{"UNKNOWN"};
    switch (state) {
        case NagiosState::kOk:
            word = "OK";
            break;
        case NagiosState::kWarning:
            word = "WARNING";
            break;
        case NagiosState::kCritical:
            word = "CRITICAL";
            break;
        case NagiosState::kUnknown:
        default:
            break;
    }
    return word;
}

}  // namespace

bool limits_in_order(const NagiosLimits& limits) noexcept {
    if (limits.warning.is_percent != limits.critical.is_percent) {
        return true;
    }
    return limits.warning.is_percent ? (limits.critical.percent <= limits.warning.percent)
                                     : (limits.critical.bytes <= limits.warning.bytes);
}

NagiosReport nagios_report(const Reading& reading, const NagiosLimits& limits) {
    if (reading.total == 0U) {
        return nagios_unknown(reading.mount + " has no size to measure");
    }
    NagiosReport report{};
    if (is_below(reading, limits.critical)) {
        report.state = NagiosState::kCritical;
    } else if (is_below(reading, limits.warning)) {
        report.state = NagiosState::kWarning;
    } else {
        report.state = NagiosState::kOk;
    }
    const std::uint64_t available{std::min(reading.available, reading.total)};
    const std::string free_percent{percent_text(permille_of(available, reading.total))};
    report.line = "SPACE " + std::string{state_word(report.state)} + " - " + reading.mount + ": " + free_percent +
                  "% free (" + core::format_bytes(available) + " of " + core::format_bytes(reading.total) +
                  ") | free=" + std::to_string(available) + "B;" +
                  std::to_string(limit_bytes(limits.warning, reading.total)) + ";" +
                  std::to_string(limit_bytes(limits.critical, reading.total)) + ";0;" + std::to_string(reading.total) +
                  " free_percent=" + free_percent + "%;" + limit_percent(limits.warning, reading.total) + ";" +
                  limit_percent(limits.critical, reading.total) + ";0;100";
    return report;
}

NagiosReport nagios_unknown(const std::string_view reason) {
    NagiosReport report{};
    report.state = NagiosState::kUnknown;
    report.line = "SPACE UNKNOWN - " + std::string{reason};
    return report;
}

Verdict decide(const Reading& reading, const Threshold& threshold) {
    Verdict verdict{};
    verdict.permille = permille_of(reading.available, reading.total);
    verdict.low = (reading.total != 0U) && is_below(reading, threshold);
    const std::string_view pattern{
        verdict.low
            ? tr("Low disk space on {0}: {1} free of {2} ({3}%), below the limit of {4}. Free means what an "
                 "ordinary user can still write; blocks reserved for root are not counted.")
            : tr("Enough disk space on {0}: {1} free of {2} ({3}%), not below the limit of {4}. Free means what "
                 "an ordinary user can still write; blocks reserved for root are not counted.")};
    verdict.message =
        fill(pattern, {reading.mount, core::format_bytes(reading.available), core::format_bytes(reading.total),
                       percent_text(verdict.permille), limit_text(threshold)});
    return verdict;
}

bool has_desktop_session(const platform::Variables& variables) {
    constexpr std::array<std::string_view, 3U> kNames{"DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS"};
    return std::any_of(kNames.begin(), kNames.end(), [&variables](const std::string_view name) {
        const auto found{variables.find(std::string{name})};
        return (found != variables.end()) && !found->second.empty();
    });
}

NotifyMode effective_mode(const NotifyMode mode, const bool session, const bool has_notify_send) noexcept {
    if (mode != NotifyMode::kAuto) {
        return mode;
    }
    return (session && has_notify_send) ? NotifyMode::kDesktop : NotifyMode::kLog;
}

Command desktop_command(const std::string& program, const Verdict& verdict, const platform::Variables& environment) {
    Command command{};
    command.what = "desktop notification";
    command.arguments = {program,
                         "--app-name=housewerk",
                         "--urgency=critical",
                         "--",
                         std::string{tr("Housewerk: low disk space")},
                         verdict.message};
    command.environment = environment;
    return command;
}

Command log_command(const std::string& program, const Verdict& verdict) {
    Command command{};
    command.what = "log entry";
    command.arguments = {program, "-t", "housewerk", "-p", "user.warning", "--", verdict.message};
    return command;
}

Command hook_command(const std::string& program, const Reading& reading, const Verdict& verdict,
                     const platform::Variables& environment) {
    Command command{};
    command.what = "hook " + program;
    command.arguments = {program};
    command.environment = environment;
    command.environment["HOUSE_MOUNT"] = reading.mount;
    command.environment["HOUSE_FREE_BYTES"] = std::to_string(reading.available);
    command.environment["HOUSE_FREE_PERCENT"] = percent_text(verdict.permille);
    return command;
}

std::vector<ActionResult> run_commands(const std::vector<Command>& commands, const Runner& runner) {
    std::vector<ActionResult> results{};
    results.reserve(commands.size());
    for (const Command& command : commands) {
        ActionResult result{};
        result.what = command.what;
        std::string output{};
        const takt::Status status{runner(command, output)};
        result.ok = takt::is_ok(status);
        if (!result.ok) {
            result.detail = output.empty() ? std::string{tr("it failed")} : output;
            while (!result.detail.empty() && (result.detail.back() == '\n')) {
                result.detail.pop_back();
            }
        }
        results.push_back(std::move(result));
    }
    return results;
}

Runner spawn_runner(const std::chrono::milliseconds timeout, const std::atomic<bool>* cancel) {
    return [timeout, cancel](const Command& command, std::string& output) {
        platform::SpawnOptions options{};
        options.arguments = command.arguments;
        options.environment = command.environment;
        options.timeout = timeout;
        options.max_output = std::size_t{64U} * 1024U;
        options.cancel = cancel;
        platform::SpawnResult result{};
        const takt::Status status{platform::run_program(options, result)};
        output = result.errors.empty() ? result.output : result.errors;
        if (!takt::is_ok(status)) {
            if (status == takt::Status::kNotFound) {
                output = std::string{tr("the program cannot be started")};
            }
            return status;
        }
        if (result.timed_out) {
            output =
                fill(tr("it did not finish in {0} seconds and was ended"), {std::to_string(timeout.count() / 1000)});
            return takt::Status::kTimeout;
        }
        return result.succeeded() ? takt::Status::kOk : takt::Status::kSystemError;
    };
}

}  // namespace house::check_space
