/// @file restart_format.hpp
/// @brief `check-restart`'s output: text for people, JSON (schema 1), and the Nagios plugin line.

#ifndef HOUSE_FEATURES_RESTART_RESTART_FORMAT_HPP
#define HOUSE_FEATURES_RESTART_RESTART_FORMAT_HPP

#include <cstdint>
#include <string>
#include <string_view>

#include "features/restart/restart.hpp"

namespace house::restart {

/// @return "system-service", "user-service", "session"... as in the JSON.
[[nodiscard]] std::string_view kind_name(Kind kind) noexcept;

/// @return the reboot's sentence: needed and why, not needed, or not checked and why.
[[nodiscard]] std::string reboot_text(const RebootCheck& reboot);

/// @return what to do for @p restart, one sentence: the command (as that user for user units), or what to do by
///         hand (log out, restart the container, restart the program), with the caution when there is one.
[[nodiscard]] std::string advice_text(const Restart& restart);

/// @return what runs the old code: "nginx (812, 813)", the files, and "and N more".
[[nodiscard]] std::string processes_text(const Restart& restart);
[[nodiscard]] std::string files_text(const Restart& restart);

/// @return the heading of @p restart: the unit, "session 3 of bob" or the program's name.
[[nodiscard]] std::string title_text(const Restart& restart);

/// @return the sentence for a check that found nothing to restart: about every process with root (or when all
///         could be read), about the user's own processes otherwise.
[[nodiscard]] std::string nothing_text(const Report& report);

/// @return the note for a check without root (other users' processes not read), empty with root.
[[nodiscard]] std::string coverage_text(const Report& report);

[[nodiscard]] std::string render_text(const Report& report);
[[nodiscard]] std::string render_json(const Report& report);

/// The states of the Nagios plugin guidelines, whose values are the exit codes.
enum class NagiosState : std::uint8_t { kOk = 0U, kWarning = 1U, kCritical = 2U, kUnknown = 3U };

struct NagiosReport final {
    NagiosState state{NagiosState::kUnknown};
    /// "RESTART WARNING - reboot needed; 2 services, 1 session to restart | services=2;;;0 ..." (English and
    /// untranslated, like JSON: the monitoring system and its users' rules read it).
    std::string line;
};

/// @return WARNING when a reboot or a restart is needed, else OK; UNKNOWN without root (other users' processes,
///         and so the services, cannot be read). Performance data: services, user_services, sessions, programs,
///         reboot (0 or 1).
[[nodiscard]] NagiosReport nagios_report(const Report& report);

}  // namespace house::restart

#endif  // HOUSE_FEATURES_RESTART_RESTART_FORMAT_HPP
