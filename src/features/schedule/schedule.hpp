/// @file schedule.hpp
/// @brief Scheduled cleans (docs/FEATURES.md, 5): a systemd timer runs `housewerk clean --scheduled --ticked
///        --group=...` daily or weekly, on AC power, at idle priority, for at most two hours. A user gets a user
///        timer; root gets a system timer, which the policy's unattended rules limit like any clean nobody watches.
///        Without systemd, a line in the crontab does the same (without the power condition).
///
/// Only files and crontab lines that carry Housewerk's marker are ever changed or removed.

#ifndef HOUSE_FEATURES_SCHEDULE_SCHEDULE_HPP
#define HOUSE_FEATURES_SCHEDULE_SCHEDULE_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "takt/core/status.hpp"

namespace house::schedule {

enum class Frequency : std::uint8_t { kDaily, kWeekly };

struct ScheduleSpec final {
    Frequency frequency{Frequency::kDaily};
    std::uint32_t hour{3U};
    std::uint32_t minute{30U};
    /// Also the developer caches (always the safe items).
    bool developer{false};
};

/// The first line of every file Housewerk writes, and the comment after its crontab line.
inline constexpr std::string_view kMarker{"# housewerk-schedule:"};
inline constexpr std::string_view kUnitName{"housewerk-clean"};

/// @return "03:30" parsed into @p hour and @p minute; false for anything else.
[[nodiscard]] bool parse_time(std::string_view text, std::uint32_t& hour, std::uint32_t& minute) noexcept;

/// @return "daily 03:30" or "weekly 03:30 developer": what the marker line records.
[[nodiscard]] std::string spec_words(const ScheduleSpec& spec);
/// Reads spec_words() back from the text after the marker. @return false when it is not such words.
[[nodiscard]] bool parse_spec_words(std::string_view text, ScheduleSpec& spec);
/// @return the spec recorded in @p file_text (a unit or a crontab): its first marker line. false when none.
[[nodiscard]] bool find_spec(std::string_view file_text, ScheduleSpec& spec);

/// @return "every day at 03:30: the ticked safe items" and the like, for people.
[[nodiscard]] std::string describe(const ScheduleSpec& spec);

/// @return the arguments after the program: {"clean", "--scheduled", "--ticked", "--group=safe[,developer]"}.
[[nodiscard]] std::vector<std::string> clean_arguments(const ScheduleSpec& spec);

/// @return the .service unit running @p program (an absolute path).
[[nodiscard]] std::string service_unit(const ScheduleSpec& spec, std::string_view program);
/// @return the .timer unit.
[[nodiscard]] std::string timer_unit(const ScheduleSpec& spec);
/// @return the crontab line (with its marker comment) running @p program.
[[nodiscard]] std::string cron_line(const ScheduleSpec& spec, std::string_view program);
/// @return @p crontab without Housewerk's lines, then with @p line added (none when empty).
[[nodiscard]] std::string replace_cron_line(std::string_view crontab, std::string_view line);

enum class Via : std::uint8_t { kSystemd, kCron };

/// Runs a program and waits: arguments[0] absolute; @p input to its stdin; its stdout into @p output.
/// @return kOk when it ran and exited with 0; an error otherwise (its stderr in @p output).
using Runner = std::function<takt::Status(const std::vector<std::string>& arguments, const std::string& input,
                                          std::string& output)>;

/// Where and how a schedule is kept on this machine.
struct Setup final {
    Via via{Via::kSystemd};
    bool system{false};     ///< root: a system timer (/etc/systemd/system), systemctl without --user
    std::string unit_dir;   ///< where the two units go
    std::string systemctl;  ///< absolute path
    std::string crontab;    ///< absolute path, for kCron
    Runner run;
};

/// @return the setup for this process: systemd when /run/systemd/system exists (else cron), the user's unit folder
///         ($XDG_CONFIG_HOME/systemd/user) or, as root, /etc/systemd/system; programs found in the safe path.
[[nodiscard]] Setup detect_setup();

struct ScheduleState final {
    bool installed{false};
    ScheduleSpec spec;
    std::string detail;  ///< systemd: "active, next run Mon 2026-12-14 03:30" and the like; cron: the line
};

/// Writes the units and enables the timer (or sets the crontab line), replacing Housewerk's earlier schedule.
/// @return kOk; kNotFound when systemctl or crontab is missing; the errors of writing; kSystemError when a program
///         failed (@p message says what it printed).
[[nodiscard]] takt::Status install(const Setup& setup, const ScheduleSpec& spec, std::string_view program,
                                   std::string& message);
/// Disables the timer and removes the units (only files with the marker), or the crontab line.
[[nodiscard]] takt::Status remove(const Setup& setup, std::string& message);
/// @return what is set up now.
[[nodiscard]] ScheduleState read_state(const Setup& setup);

}  // namespace house::schedule

#endif  // HOUSE_FEATURES_SCHEDULE_SCHEDULE_HPP
