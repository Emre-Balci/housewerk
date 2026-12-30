// Free-space check: thresholds, the decision at the edge, the texts, the commands that notify or run the hook, and
// running them through a fake runner. Nothing here notifies anybody or calls logger.

#include <cstdint>
#include <string>
#include <vector>

#include "features/check_space/check_space.hpp"
#include "test_framework.hpp"

namespace cs = house::check_space;

namespace {

constexpr std::uint64_t kGiB{std::uint64_t{1U} << 30U};

[[nodiscard]] cs::Reading reading(const std::uint64_t total, const std::uint64_t available) {
    cs::Reading value{};
    value.mount = "/";
    value.total = total;
    value.available = available;
    return value;
}

}  // namespace

TEST_CASE(check_space_parses_thresholds) {
    std::uint32_t percent{0U};
    CHECK(takt::is_ok(cs::parse_percent("10", percent)));
    CHECK(percent == 10U);
    CHECK(takt::is_ok(cs::parse_percent("99", percent)));
    CHECK(!takt::is_ok(cs::parse_percent("0", percent)));
    CHECK(!takt::is_ok(cs::parse_percent("100", percent)));
    CHECK(!takt::is_ok(cs::parse_percent("", percent)));
    CHECK(!takt::is_ok(cs::parse_percent("-5", percent)));
    CHECK(!takt::is_ok(cs::parse_percent("5%", percent)));
    CHECK(!takt::is_ok(cs::parse_percent("1.5", percent)));
    std::uint64_t bytes{0U};
    CHECK(takt::is_ok(cs::parse_gigabytes("20", bytes)));
    CHECK(bytes == (20U * kGiB));
    CHECK(!takt::is_ok(cs::parse_gigabytes("0", bytes)));
    CHECK(!takt::is_ok(cs::parse_gigabytes("99999999999999999999999", bytes)));
    CHECK(!takt::is_ok(cs::parse_gigabytes("2000000", bytes)));
    CHECK(!takt::is_ok(cs::parse_gigabytes("20GB", bytes)));
}

TEST_CASE(check_space_parses_notify_modes) {
    cs::NotifyMode mode{cs::NotifyMode::kNone};
    CHECK(takt::is_ok(cs::parse_notify_mode("auto", mode)));
    CHECK(mode == cs::NotifyMode::kAuto);
    CHECK(takt::is_ok(cs::parse_notify_mode("desktop", mode)));
    CHECK(mode == cs::NotifyMode::kDesktop);
    CHECK(takt::is_ok(cs::parse_notify_mode("log", mode)));
    CHECK(mode == cs::NotifyMode::kLog);
    CHECK(takt::is_ok(cs::parse_notify_mode("none", mode)));
    CHECK(mode == cs::NotifyMode::kNone);
    CHECK(!takt::is_ok(cs::parse_notify_mode("Desktop", mode)));
    CHECK(!takt::is_ok(cs::parse_notify_mode("", mode)));
}

TEST_CASE(check_space_decides_by_percent_and_bytes) {
    const cs::Threshold ten_percent{};
    CHECK(!cs::decide(reading(100U * kGiB, 10U * kGiB), ten_percent).low);  // exactly at the limit is fine
    CHECK(cs::decide(reading(100U * kGiB, (10U * kGiB) - 1U), ten_percent).low);
    CHECK(!cs::decide(reading(100U * kGiB, 90U * kGiB), ten_percent).low);
    CHECK(cs::decide(reading(100U * kGiB, 0U), ten_percent).low);
    cs::Threshold twenty_gb{};
    twenty_gb.is_percent = false;
    twenty_gb.bytes = 20U * kGiB;
    CHECK(cs::decide(reading(1000U * kGiB, 19U * kGiB), twenty_gb).low);
    CHECK(!cs::decide(reading(1000U * kGiB, 20U * kGiB), twenty_gb).low);
    // A file system without size is not "low": there is nothing to measure.
    CHECK(!cs::decide(reading(0U, 0U), ten_percent).low);
    // Huge sizes (exabytes) do not overflow.
    const std::uint64_t huge{std::uint64_t{1U} << 62U};
    CHECK(!cs::decide(reading(huge, huge / 2U), ten_percent).low);
    CHECK(cs::decide(reading(huge, huge / 20U), ten_percent).low);
}

TEST_CASE(check_space_texts_are_honest) {
    const cs::Threshold ten_percent{};
    const cs::Verdict low{cs::decide(reading(50U * kGiB, 4U * kGiB), ten_percent)};
    CHECK(low.permille == 80U);
    CHECK(cs::percent_text(low.permille) == "8.0");
    CHECK(low.message.find("Low disk space on /") == 0U);
    CHECK(low.message.find("4.0 GiB free of 50.0 GiB (8.0%)") != std::string::npos);
    CHECK(low.message.find("10% of the file system") != std::string::npos);
    CHECK(low.message.find("reserved for root") != std::string::npos);
    const cs::Verdict fine{cs::decide(reading(50U * kGiB, 40U * kGiB), ten_percent)};
    CHECK(fine.message.find("Enough disk space") == 0U);
    CHECK(cs::percent_text(1000U) == "100.0");
    CHECK(cs::percent_text(5U) == "0.5");
}

TEST_CASE(check_space_nagios_states_at_the_edges) {
    const cs::NagiosLimits limits{};  // WARNING below 20%, CRITICAL below 10%
    CHECK(cs::nagios_report(reading(100U * kGiB, 50U * kGiB), limits).state == cs::NagiosState::kOk);
    CHECK(cs::nagios_report(reading(100U * kGiB, 20U * kGiB), limits).state == cs::NagiosState::kOk);  // at the limit
    CHECK(cs::nagios_report(reading(100U * kGiB, (20U * kGiB) - 1U), limits).state == cs::NagiosState::kWarning);
    CHECK(cs::nagios_report(reading(100U * kGiB, 10U * kGiB), limits).state == cs::NagiosState::kWarning);
    CHECK(cs::nagios_report(reading(100U * kGiB, (10U * kGiB) - 1U), limits).state == cs::NagiosState::kCritical);
    CHECK(cs::nagios_report(reading(100U * kGiB, 0U), limits).state == cs::NagiosState::kCritical);
    // Nothing to measure: UNKNOWN, not OK.
    const cs::NagiosReport empty{cs::nagios_report(reading(0U, 0U), limits)};
    CHECK(empty.state == cs::NagiosState::kUnknown);
    CHECK(empty.line.find("SPACE UNKNOWN - /") == 0U);
    // Limits in gigabytes.
    cs::NagiosLimits gigabytes{};
    gigabytes.warning = cs::Threshold{false, 0U, 50U * kGiB};
    gigabytes.critical = cs::Threshold{false, 0U, 5U * kGiB};
    CHECK(cs::nagios_report(reading(1000U * kGiB, 49U * kGiB), gigabytes).state == cs::NagiosState::kWarning);
    CHECK(cs::nagios_report(reading(1000U * kGiB, 4U * kGiB), gigabytes).state == cs::NagiosState::kCritical);
    // The values are the exit codes of the plugin guidelines.
    CHECK(static_cast<int>(cs::NagiosState::kOk) == 0);
    CHECK(static_cast<int>(cs::NagiosState::kWarning) == 1);
    CHECK(static_cast<int>(cs::NagiosState::kCritical) == 2);
    CHECK(static_cast<int>(cs::NagiosState::kUnknown) == 3);
}

TEST_CASE(check_space_nagios_line_has_performance_data) {
    const cs::NagiosReport report{cs::nagios_report(reading(100U * kGiB, 15U * kGiB), cs::NagiosLimits{})};
    CHECK(report.line ==
          "SPACE WARNING - /: 15.0% free (15.0 GiB of 100.0 GiB) | free=16106127360B;21474836480;10737418240;0;"
          "107374182400 free_percent=15.0%;20;10;0;100");
    // A limit in gigabytes is given as a share too, and the other way round.
    cs::NagiosLimits mixed{};
    mixed.critical = cs::Threshold{false, 0U, 5U * kGiB};
    const cs::NagiosReport other{cs::nagios_report(reading(100U * kGiB, 50U * kGiB), mixed)};
    CHECK(other.line.find("free=53687091200B;21474836480;5368709120;0;107374182400") != std::string::npos);
    CHECK(other.line.find("free_percent=50.0%;20;5.0;0;100") != std::string::npos);
    CHECK(cs::nagios_unknown("no such mount").line == "SPACE UNKNOWN - no such mount");
}

TEST_CASE(check_space_nagios_limits_must_be_in_order) {
    cs::NagiosLimits limits{};
    CHECK(cs::limits_in_order(limits));
    limits.critical.percent = 30U;  // critical above warning (20)
    CHECK(!cs::limits_in_order(limits));
    limits.critical.percent = 20U;  // equal: never WARNING, still allowed
    CHECK(cs::limits_in_order(limits));
    limits.warning = cs::Threshold{false, 0U, 10U * kGiB};
    limits.critical = cs::Threshold{false, 0U, 20U * kGiB};
    CHECK(!cs::limits_in_order(limits));
    limits.critical = cs::Threshold{true, 5U, 0U};  // different units cannot be compared
    CHECK(cs::limits_in_order(limits));
}

TEST_CASE(check_space_picks_the_notification) {
    house::platform::Variables none{};
    CHECK(!cs::has_desktop_session(none));
    none["DISPLAY"] = "";
    CHECK(!cs::has_desktop_session(none));
    house::platform::Variables wayland{};
    wayland["WAYLAND_DISPLAY"] = "wayland-0";
    CHECK(cs::has_desktop_session(wayland));
    CHECK(cs::effective_mode(cs::NotifyMode::kAuto, true, true) == cs::NotifyMode::kDesktop);
    CHECK(cs::effective_mode(cs::NotifyMode::kAuto, true, false) == cs::NotifyMode::kLog);
    CHECK(cs::effective_mode(cs::NotifyMode::kAuto, false, true) == cs::NotifyMode::kLog);
    CHECK(cs::effective_mode(cs::NotifyMode::kDesktop, false, false) == cs::NotifyMode::kDesktop);
    CHECK(cs::effective_mode(cs::NotifyMode::kNone, true, true) == cs::NotifyMode::kNone);
    CHECK(cs::effective_mode(cs::NotifyMode::kLog, true, true) == cs::NotifyMode::kLog);
}

TEST_CASE(check_space_builds_commands_without_a_shell) {
    const cs::Reading space{reading(50U * kGiB, (4U * kGiB) + 1U)};
    const cs::Verdict verdict{cs::decide(space, cs::Threshold{})};
    house::platform::Variables environment{};
    environment["HOME"] = "/home/x";
    const cs::Command log{cs::log_command("/usr/bin/logger", verdict)};
    CHECK(log.arguments.front() == "/usr/bin/logger");
    CHECK(log.arguments.back() == verdict.message);  // the whole text is one argument
    const cs::Command desktop{cs::desktop_command("/usr/bin/notify-send", verdict, environment)};
    CHECK(desktop.arguments.back() == verdict.message);
    CHECK(desktop.environment.at("HOME") == "/home/x");
    const cs::Command hook{cs::hook_command("/opt/hook; rm -rf /", space, verdict, environment)};
    CHECK(hook.arguments.size() == 1U);
    CHECK(hook.environment.at("HOUSE_MOUNT") == "/");
    CHECK(hook.environment.at("HOUSE_FREE_BYTES") == std::to_string((4U * kGiB) + 1U));
    CHECK(hook.environment.at("HOUSE_FREE_PERCENT") == "8.0");
    CHECK(hook.environment.at("HOME") == "/home/x");
}

TEST_CASE(check_space_runs_every_command_and_reports_failures) {
    const cs::Verdict verdict{cs::decide(reading(50U * kGiB, kGiB), cs::Threshold{})};
    const std::vector<cs::Command> commands{cs::log_command("/usr/bin/logger", verdict),
                                            cs::hook_command("/opt/hook", reading(50U * kGiB, kGiB), verdict, {})};
    std::vector<std::string> started{};
    const cs::Runner runner{[&started](const cs::Command& command, std::string& output) {
        started.push_back(command.arguments.front());
        if (command.arguments.front() == "/usr/bin/logger") {
            output = "no socket\n";
            return takt::Status::kSystemError;
        }
        return takt::Status::kOk;
    }};
    const std::vector<cs::ActionResult> results{cs::run_commands(commands, runner)};
    CHECK(started == (std::vector<std::string>{"/usr/bin/logger", "/opt/hook"}));  // a failure does not stop the next
    CHECK(results.size() == 2U);
    CHECK(!results[0].ok);
    CHECK(results[0].detail == "no socket");
    CHECK(results[1].ok);
}
