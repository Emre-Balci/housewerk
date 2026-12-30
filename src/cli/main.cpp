// The command line: `housewerk` and `housewerk-light` are this file built with different feature lists
// (CMakeLists.txt). HOUSE_PROGRAM_NAME and HOUSE_LIGHT come from the target.

#include <unistd.h>

#include <cstddef>
#include <string>
#include <string_view>

#include "cli/all_commands.hpp"
#include "cli/cancel.hpp"
#include "cli/cli_context.hpp"
#include "cli/elevate.hpp"
#include "cli/exit_codes.hpp"
#include "platform/output.hpp"
#include "takt/cli/command_line.hpp"
#include "takt/core/assert.hpp"

namespace {

/// Room for every command of every feature; registering more is a programming error (asserted).
constexpr std::size_t kMaxCommands{64U};
/// `clean --item=<id> ...` may name many items.
constexpr std::size_t kMaxTokens{512U};

constexpr std::string_view kProgramName{HOUSE_PROGRAM_NAME};
constexpr bool kLight{HOUSE_LIGHT != 0};

using Commands = takt::CommandLine<kMaxCommands, kMaxTokens>;

}  // namespace

int main(const int argc, const char* const* const argv) {
    house::cli::install_cancel_handlers();
    house::platform::ignore_broken_pipes();
    const takt::CommandOutput out{[](const std::string_view text) noexcept {
        // Nothing useful can be done when stdout is gone (a closed pipe): the exit code still tells.
        static_cast<void>(house::platform::write_all(STDOUT_FILENO, text));
    }};
    const takt::CommandOutput errors{[](const std::string_view text) noexcept {
        static_cast<void>(house::platform::write_all(STDERR_FILENO, text));
    }};

    Commands commands{};
    house::cli::CliContext context{commands, kLight};
    context.terminal.input = house::platform::is_terminal(STDIN_FILENO);
    context.terminal.output = house::platform::is_terminal(STDOUT_FILENO);
    context.terminal.width = context.terminal.output ? house::platform::terminal_width(STDOUT_FILENO) : 0U;
    context.cancel = &house::cli::cancel_flag();
    context.errors = &errors;

    takt::Status status{house::cli::register_all_commands(context, kProgramName)};
    // A command that cannot be registered (a duplicate name, too many commands) is a bug in this program.
    TAKT_ASSERT(takt::is_ok(status));

    status = commands.execute(argc, argv, out);
    // A command that needed root may be run again through sudo, which asks for the password itself.
    int sudo_status{0};
    if (house::cli::offer_sudo(context, argc, argv, errors, sudo_status) == house::cli::SudoOutcome::kRan) {
        return sudo_status;
    }
    house::cli::ExitCode code{house::cli::exit_code_for(status)};
    if (context.cancelled()) {
        code = house::cli::ExitCode::kCancelled;
    } else if (takt::is_ok(status) && context.has_outcome) {
        code = context.outcome;
    } else {
        // The command's Status decides.
    }
    return house::cli::to_int(code);
}
