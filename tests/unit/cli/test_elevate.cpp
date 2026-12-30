// Running a command again through sudo: the words, when it is offered, and that nothing is asked without a person.

#include <array>
#include <string>
#include <vector>

#include "cli/cli_context.hpp"
#include "cli/elevate.hpp"
#include "takt/cli/command_line.hpp"
#include "test_framework.hpp"

namespace {

using house::cli::CliContext;
using house::cli::ExitCode;

constexpr std::size_t kMaxCommands{4U};
constexpr std::size_t kMaxTokens{16U};
using Commands = takt::CommandLine<kMaxCommands, kMaxTokens>;

/// A context with a person at the terminal, whose command asked for root.
void make_asking(CliContext& context) {
    context.terminal.input = true;
    context.terminal.output = true;
    context.want_root("2 of the chosen items need root.");
}

}  // namespace

TEST_CASE(sudo_runs_the_same_words_after_a_double_dash) {
    const std::array<const char*, 4U> argv{"housewerk", "clean", "--group=system", "--dry-run"};
    const std::vector<std::string> words{
        house::cli::sudo_arguments("/usr/bin/sudo", "/usr/bin/housewerk", static_cast<int>(argv.size()), argv.data())};
    CHECK(words == (std::vector<std::string>{"/usr/bin/sudo", "--", "/usr/bin/housewerk", "clean", "--group=system",
                                             "--dry-run"}));
    // A word that looks like one of sudo's options stays the command's: it comes after "--" and the program.
    const std::array<const char*, 2U> odd{"housewerk", "-u"};
    CHECK(house::cli::sudo_arguments("/usr/bin/sudo", "/opt/housewerk", 2, odd.data()).back() == "-u");
    const std::array<const char*, 1U> bare{"housewerk"};
    CHECK(house::cli::sudo_arguments("/usr/bin/sudo", "/opt/housewerk", 1, bare.data()).size() == 3U);
}

TEST_CASE(sudo_is_offered_only_to_a_person_whose_command_needed_root) {
    Commands commands{};
    {
        CliContext context{commands};
        make_asking(context);
        CHECK(context.root_reason == "2 of the chosen items need root.");
        CHECK(house::cli::should_offer_sudo(context, false));
        CHECK(!house::cli::should_offer_sudo(context, true));  // root already
    }
    {
        CliContext context{commands};
        context.terminal.input = true;
        context.terminal.output = true;
        CHECK(!house::cli::should_offer_sudo(context, false));  // nothing needed root
    }
    {
        CliContext context{commands};
        make_asking(context);
        context.terminal.input = false;  // a script, a pipe, a timer
        CHECK(!house::cli::should_offer_sudo(context, false));
        context.terminal.input = true;
        context.terminal.output = false;  // output into a file
        CHECK(!house::cli::should_offer_sudo(context, false));
    }
    {
        CliContext context{commands};
        make_asking(context);
        context.set_outcome(ExitCode::kAborted);  // the person said no to the clean
        CHECK(!house::cli::should_offer_sudo(context, false));
        context.set_outcome(ExitCode::kCancelled);
        CHECK(!house::cli::should_offer_sudo(context, false));
        context.set_outcome(ExitCode::kPartial);  // done in part: the rest may need root
        CHECK(house::cli::should_offer_sudo(context, false));
    }
    {
        const std::atomic<bool> cancelled{true};
        CliContext context{commands};
        make_asking(context);
        context.cancel = &cancelled;
        CHECK(!house::cli::should_offer_sudo(context, false));
    }
}

TEST_CASE(sudo_is_not_offered_without_a_terminal) {
    Commands commands{};
    CliContext context{commands};
    context.want_root("needs root");
    std::string written{};
    const takt::CommandOutput prompt{[&written](const std::string_view text) noexcept { written += text; }};
    const std::array<const char*, 2U> argv{"housewerk", "plan"};
    int status{-1};
    CHECK(house::cli::offer_sudo(context, 2, argv.data(), prompt, status) == house::cli::SudoOutcome::kNotOffered);
    CHECK(written.empty());
    CHECK(status == -1);
}
