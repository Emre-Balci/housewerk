/// @file check_space.hpp
/// @brief The free-space check: thresholds, the decision, the texts, and the commands that notify or run a hook.
///
/// "Free" here is what an ordinary user may still write (statvfs f_bavail), not the blocks reserved for root: that is
/// the number a full-disk error is about. The decision and the texts are pure; the programs (notify-send, logger, the
/// --exec hook) are started through a Runner, so tests give a fake one and never notify anybody.

#ifndef HOUSE_FEATURES_CHECK_SPACE_CHECK_SPACE_HPP
#define HOUSE_FEATURES_CHECK_SPACE_CHECK_SPACE_HPP

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "platform/environment.hpp"
#include "takt/core/status.hpp"

namespace house::check_space {

inline constexpr std::uint32_t kDefaultPercent{10U};
inline constexpr std::uint32_t kMaxPercent{99U};
inline constexpr std::uint64_t kMaxGigabytes{std::uint64_t{1U} << 20U};  ///< 1 PiB
inline constexpr std::uint64_t kBytesPerGigabyte{std::uint64_t{1U} << 30U};

/// The limit below which the space is low: a share of the file system, or a number of bytes.
struct Threshold final {
    bool is_percent{true};
    std::uint32_t percent{kDefaultPercent};  ///< when is_percent: 1..kMaxPercent
    std::uint64_t bytes{0U};                 ///< otherwise
};

/// @return kOk and the percent for "10" (1 to 99, digits only); kInvalidArgument otherwise.
[[nodiscard]] takt::Status parse_percent(std::string_view text, std::uint32_t& percent) noexcept;
/// @return kOk and the bytes for "20" (whole gigabytes, 1 to kMaxGigabytes; a gigabyte is 1024^3 bytes, as the
///         sizes Housewerk prints); kInvalidArgument otherwise.
[[nodiscard]] takt::Status parse_gigabytes(std::string_view text, std::uint64_t& bytes) noexcept;

enum class NotifyMode : std::uint8_t { kAuto, kDesktop, kLog, kNone };

/// @return kOk and the mode for "auto", "desktop", "log" or "none"; kInvalidArgument otherwise.
[[nodiscard]] takt::Status parse_notify_mode(std::string_view text, NotifyMode& mode) noexcept;
[[nodiscard]] std::string_view to_string(NotifyMode mode) noexcept;

/// The space of one file system as statvfs gave it.
struct Reading final {
    std::string mount;  ///< the mount point reported
    std::uint64_t total{0U};
    std::uint64_t available{0U};  ///< what an ordinary user may still use
};

struct Verdict final {
    bool low{false};
    std::uint32_t permille{0U};  ///< available / total in thousandths (1000 = all free)
    std::string message;         ///< one honest sentence, for people and for the log
};

/// @return whether @p reading is below @p threshold ("below": exactly at the limit is still fine), with the text.
///         A reading with total 0 is never low (nothing to measure); the caller reports that.
[[nodiscard]] Verdict decide(const Reading& reading, const Threshold& threshold);

/// @return "12.3" for 123 thousandths.
[[nodiscard]] std::string percent_text(std::uint32_t permille);

/// `check-space --nagios`: the states of the Nagios plugin guidelines, whose values are the exit codes.
enum class NagiosState : std::uint8_t { kOk = 0U, kWarning = 1U, kCritical = 2U, kUnknown = 3U };

inline constexpr std::uint32_t kDefaultWarningPercent{20U};
inline constexpr std::uint32_t kDefaultCriticalPercent{10U};

/// WARNING below @ref warning, CRITICAL below @ref critical (free space, as decide() measures it).
struct NagiosLimits final {
    Threshold warning{true, kDefaultWarningPercent, 0U};
    Threshold critical{true, kDefaultCriticalPercent, 0U};
};

/// @return false when both limits are in the same unit and @p limits.critical is above @p limits.warning (the
///         critical one must be the lower free space). Limits in different units cannot be compared and are accepted.
[[nodiscard]] bool limits_in_order(const NagiosLimits& limits) noexcept;

struct NagiosReport final {
    NagiosState state{NagiosState::kUnknown};
    /// One line for the monitoring system: "SPACE WARNING - /: 14.2% free (31.4 GiB of 220.6 GiB) | free=...".
    /// English and untranslated, like JSON: the monitoring system and its users' rules read it.
    std::string line;
};

/// @return CRITICAL when @p reading is below the critical limit, else WARNING below the warning limit, else OK; with
///         the status line and its performance data: `free=<bytes>B;<warn>;<crit>;0;<total>` and
///         `free_percent=<x.y>%;<warn>;<crit>;0;100`, each limit given in both units. Total 0 is UNKNOWN.
[[nodiscard]] NagiosReport nagios_report(const Reading& reading, const NagiosLimits& limits);

/// @return the UNKNOWN line for @p reason ("SPACE UNKNOWN - <reason>").
[[nodiscard]] NagiosReport nagios_unknown(std::string_view reason);

/// @return true when a desktop session is visible in @p variables (DISPLAY, WAYLAND_DISPLAY or
///         DBUS_SESSION_BUS_ADDRESS set and not empty).
[[nodiscard]] bool has_desktop_session(const platform::Variables& variables);

/// @return the mode that will really run: kAuto becomes kDesktop with a session and notify-send, else kLog; the
///         others stay. Pure: whether notify-send exists is given.
[[nodiscard]] NotifyMode effective_mode(NotifyMode mode, bool session, bool has_notify_send) noexcept;

/// One program to start: arguments[0] an absolute path, never run through a shell.
struct Command final {
    std::string what;  ///< for messages: "desktop notification", "log entry", "hook"
    std::vector<std::string> arguments;
    platform::Variables environment;
};

/// Runs a command and waits for it. @return kOk when it ran and exited with 0; an error otherwise (@p output holds
/// what it said on stderr).
using Runner = std::function<takt::Status(const Command& command, std::string& output)>;

/// @return notify-send's command (title and text as separate arguments).
[[nodiscard]] Command desktop_command(const std::string& program, const Verdict& verdict,
                                      const platform::Variables& environment);
/// @return logger's command: tag "housewerk", priority user.warning (the journal, or syslog).
[[nodiscard]] Command log_command(const std::string& program, const Verdict& verdict);
/// @return the hook's command: @p program with HOUSE_MOUNT, HOUSE_FREE_BYTES and HOUSE_FREE_PERCENT added to
///         @p environment.
[[nodiscard]] Command hook_command(const std::string& program, const Reading& reading, const Verdict& verdict,
                                   const platform::Variables& environment);

struct ActionResult final {
    std::string what;
    bool ok{false};
    std::string detail;  ///< why it failed
};

/// Runs @p commands in order through @p runner; a failure does not stop the next one.
[[nodiscard]] std::vector<ActionResult> run_commands(const std::vector<Command>& commands, const Runner& runner);

/// A runner that starts the program with platform::run_program, waiting at most @p timeout.
[[nodiscard]] Runner spawn_runner(std::chrono::milliseconds timeout, const std::atomic<bool>* cancel);

}  // namespace house::check_space

#endif  // HOUSE_FEATURES_CHECK_SPACE_CHECK_SPACE_HPP
