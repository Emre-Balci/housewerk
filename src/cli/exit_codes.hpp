/// @file exit_codes.hpp
/// @brief The exit codes of the command line, the same as DiskCleaner's.

#ifndef HOUSE_CLI_EXIT_CODES_HPP
#define HOUSE_CLI_EXIT_CODES_HPP

#include <cstdint>

#include "takt/core/status.hpp"

namespace house::cli {

enum class ExitCode : std::uint8_t {
    kOk = 0U,            ///< everything asked for was done (or nothing above a note was found)
    kPartial = 1U,       ///< some items failed or were skipped, or a check found something
    kBadArguments = 2U,  ///< unknown command, bad option, no command
    kAborted = 3U,       ///< the user said no, or no terminal to ask and no --yes
    kCancelled = 4U,     ///< Ctrl+C
    // `check-space --nagios` follows the Nagios plugin guidelines instead: 0 OK, 1 WARNING (kPartial), and these two.
    kCheckCritical = 2U,  ///< --nagios: CRITICAL
    kCheckUnknown = 3U,   ///< --nagios: UNKNOWN (cannot measure, or a bad option)
};

/// @return the exit code for a command's result.
[[nodiscard]] ExitCode exit_code_for(takt::Status status) noexcept;

/// @return @p code as main()'s return value.
[[nodiscard]] constexpr int to_int(const ExitCode code) noexcept {
    return static_cast<int>(code);
}

}  // namespace house::cli

#endif  // HOUSE_CLI_EXIT_CODES_HPP
