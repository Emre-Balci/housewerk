#include "cli/elevate.hpp"

#include <unistd.h>

#include "cli/cancel.hpp"
#include "cli/prompt.hpp"
#include "core/text.hpp"
#include "platform/expected.hpp"
#include "platform/interactive.hpp"
#include "platform/spawn.hpp"

namespace house::cli {

using core::fill;
using core::tr;

std::vector<std::string> sudo_arguments(const std::string& sudo, const std::string& self, const int argc,
                                        const char* const* const argv) {
    std::vector<std::string> arguments{sudo, "--", self};
    for (int index{1}; index < argc; ++index) {
        arguments.emplace_back(argv[index]);
    }
    return arguments;
}

bool should_offer_sudo(const CliContext& context, const bool root) noexcept {
    const bool declined{context.has_outcome &&
                        ((context.outcome == ExitCode::kAborted) || (context.outcome == ExitCode::kCancelled))};
    return context.root_wanted && !root && !context.cancelled() && !declined && context.terminal.input &&
           context.terminal.output;
}

SudoOutcome offer_sudo(CliContext& context, const int argc, const char* const* const argv,
                       const takt::CommandOutput& prompt, int& exit_status) {
    if (!should_offer_sudo(context, ::geteuid() == 0U)) {
        return SudoOutcome::kNotOffered;
    }
    const Expected<std::string> sudo{platform::find_program(kSudoProgram)};
    const Expected<std::string> self{platform::self_executable()};
    if (!sudo.has_value() || !self.has_value()) {
        prompt.line(fill(tr("{0} Run it as root to do the rest (sudo is not installed here)."), {context.root_reason}));
        return SudoOutcome::kDeclined;
    }
    prompt.write("\n");
    const std::string question{
        fill(tr("{0} Run it again as root? sudo asks for your password."), {context.root_reason})};
    if (confirm(question, context, prompt) != Answer::kYes) {
        return SudoOutcome::kDeclined;
    }
    Expected<int> ended{Expected<int>::failure(takt::Status::kNotFound)};
    {
        // Ctrl+C at sudo's prompt or during the command is theirs, as for `ssh -t` from the TUI.
        const IgnoreInterrupts interrupts{};
        ended = platform::run_interactive(sudo_arguments(sudo.value(), self.value(), argc, argv));
    }
    if (!ended.has_value()) {
        prompt.line(fill(tr("error: {0} could not be started ({1})"), {sudo.value(), takt::to_string(ended.status())}));
        return SudoOutcome::kDeclined;
    }
    exit_status = ended.value();
    return SudoOutcome::kRan;
}

}  // namespace house::cli
