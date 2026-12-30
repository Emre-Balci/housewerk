/// @file elevate.hpp
/// @brief Running a command again as root through sudo, when it needed root (docs/ARCHITECTURE.md, 8.2).
///
/// A command that could not do all it was asked without root says so on its context (CliContext::want_root). After
/// it, on a terminal, the command line asks whether to run the same words again through sudo; sudo itself asks for the
/// password, on the terminal, so the password never passes through Housewerk. The command run as root makes its own
/// plan and asks its own questions, as `sudo housewerk ...` typed by hand would.

#ifndef HOUSE_CLI_ELEVATE_HPP
#define HOUSE_CLI_ELEVATE_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "cli/cli_context.hpp"
#include "takt/cli/command_line.hpp"

namespace house::cli {

/// The program name looked up for elevation, in the system folders only (platform::kSafePath).
inline constexpr std::string_view kSudoProgram{"sudo"};

/// @return the words that run this program's command again through sudo: @p sudo, "--" (so no word is read as one of
///         sudo's options), @p self, then argv[1..argc-1] unchanged.
[[nodiscard]] std::vector<std::string> sudo_arguments(const std::string& sudo, const std::string& self, int argc,
                                                      const char* const* argv);

/// @return whether to offer sudo after the command: it asked for root, it was neither cancelled nor declined by the
///         person (exit code 3), a person is at the terminal (stdin and stdout), and this process is not root.
[[nodiscard]] bool should_offer_sudo(const CliContext& context, bool root) noexcept;

enum class SudoOutcome : std::uint8_t {
    kNotOffered,  ///< should_offer_sudo() was false
    kDeclined,    ///< the person said no (or sudo is not installed: a line says so)
    kRan,         ///< sudo ran; its exit status is the command's
};

/// Asks on @p prompt (stderr) "<reason> Run it again as root? sudo asks for your password. [y/N]" when
/// should_offer_sudo(), and on yes runs sudo_arguments() at this terminal (Ctrl+C then goes to sudo and the command,
/// not to this process). @p exit_status: sudo's, when kRan.
[[nodiscard]] SudoOutcome offer_sudo(CliContext& context, int argc, const char* const* argv,
                                     const takt::CommandOutput& prompt, int& exit_status);

}  // namespace house::cli

#endif  // HOUSE_CLI_ELEVATE_HPP
