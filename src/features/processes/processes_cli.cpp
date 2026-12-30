// `housewerk check-processes [--seconds=N] [--json]` and `housewerk processes [--watch] ...` (docs/FEATURES.md, 7),
// which only look, and `housewerk send-signal PID [--signal=NAME] [--yes]`, which sends the one signal the person
// chose.

#include "features/processes/processes_cli.hpp"
#include "core/text.hpp"

#include <unistd.h>

#include <chrono>
#include <string>
#include <vector>

#include "cli/live_screen.hpp"
#include "cli/prompt.hpp"
#include "core/clock.hpp"
#include "features/processes/end_process.hpp"
#include "features/processes/packages.hpp"
#include "features/processes/processes_format.hpp"
#include "features/processes/processes_watch.hpp"
#include "features/processes/rules.hpp"
#include "features/processes/sample.hpp"
#include "platform/proc.hpp"
#include "platform/process_files.hpp"
#include "platform/users.hpp"
#include "takt/protocol/text.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::uint32_t kDefaultSeconds{3U};
constexpr std::uint32_t kMaxSeconds{60U};

[[nodiscard]] takt::Status run_check(CliContext& context, const takt::CommandArguments& arguments,
                                     const takt::CommandOutput& out) {
    const takt::Result<std::uint32_t> seconds{arguments.unsigned_option<std::uint32_t>("seconds", kDefaultSeconds)};
    const bool json{arguments.has_flag("json")};
    const std::size_t known{(arguments.option("seconds").has_value() ? 1U : 0U) + (json ? 1U : 0U)};
    if (!seconds.has_value() || (seconds.value() < 1U) || (seconds.value() > kMaxSeconds) ||
        (known != arguments.tokens().size())) {
        context.error(
            fill(tr("error: check-processes takes [--seconds=1..{0}] [--json]"), {std::to_string(kMaxSeconds)}));
        return takt::Status::kInvalidArgument;
    }
    const platform::SystemRoots roots{};
    const processes::Sample sample{
        processes::take_sample(roots, processes::SnapshotOptions{}, seconds.value(), context.cancel)};
    if (context.cancelled()) {
        context.set_outcome(ExitCode::kCancelled);
        return takt::Status::kOk;
    }
    processes::PackageLookup packages{};
    processes::RuleContext rules{};
    rules.uid = ::getuid();
    rules.root = (::geteuid() == 0U);
    rules.self_pid = ::getpid();
    rules.owner = [&packages](const std::string& path) { return packages.owner(path); };
    const std::vector<processes::Finding> findings{processes::check(sample, rules, processes::Thresholds{})};
    processes::CheckSummary summary{};
    summary.seconds = sample.seconds;
    summary.processes = sample.processes.size();
    summary.root = rules.root;
    summary.has_sockets = sample.has_sockets;
    out.line(json ? processes::render_check_json(findings, summary) : processes::render_check_text(findings, summary));
    if (processes::has_serious(findings)) {
        context.set_outcome(ExitCode::kPartial);
    }
    return takt::Status::kOk;
}

/// How long to watch a process after a signal that may end it (as End process in the window).
constexpr std::chrono::milliseconds kSignalGrace{5000};
/// Linux's largest pid_max.
constexpr std::uint32_t kMaxPid{4194304U};
/// Answers the menu takes before it gives up.
constexpr std::size_t kMenuAttempts{3U};

/// Offers the signals as a numbered list and reads the person's choice: a number or a name ("term", "SIGKILL").
/// @return kYes with @p signal set; kNo for an empty answer (nothing chosen) or three answers that are not choices.
[[nodiscard]] Answer choose_signal(const CliContext& context, const takt::CommandOutput& out,
                                   processes::Signal& signal) {
    const std::vector<processes::SignalInfo> infos{processes::signal_infos()};
    std::string menu{std::string{tr("Which signal?")} + "\n"};
    for (std::size_t index{0U}; index < infos.size(); ++index) {
        menu += fill(tr("  {0}) {1}  {2}"),
                     {std::to_string(index + 1U), std::string{infos[index].title}, infos[index].what}) +
                "\n";
    }
    out.write(menu);
    for (std::size_t attempt{0U}; attempt < kMenuAttempts; ++attempt) {
        std::string line{};
        const Answer read{ask(tr("Number or name (empty: none): "), context, out, line)};
        if ((read != Answer::kYes) || line.empty()) {
            return (read == Answer::kYes) ? Answer::kNo : read;
        }
        const takt::Result<std::size_t> number{
            takt::parse_unsigned<std::size_t>(takt::Span<const char>{line.data(), line.size()})};
        if (number.has_value() && (number.value() >= 1U) && (number.value() <= infos.size())) {
            signal = infos[number.value() - 1U].signal;
            return Answer::kYes;
        }
        if (!number.has_value() && processes::parse_signal(line, signal)) {
            return Answer::kYes;
        }
        out.line(tr("That is not one of the choices."));
    }
    return Answer::kNo;
}

/// The account of @p uid, or the number when it has none.
[[nodiscard]] std::string user_name(const platform::SystemRoots& roots, const std::uint32_t uid) {
    const Expected<std::vector<platform::Account>> accounts{platform::read_accounts(roots)};
    const platform::Account* const account{accounts.has_value() ? platform::find_account(accounts.value(), uid)
                                                                : nullptr};
    return (account != nullptr) ? account->name : std::to_string(uid);
}

/// The question before sending: which signal, to which program of whom, and what it does.
[[nodiscard]] std::string signal_question(const processes::SignalInfo& info, const processes::EndFacts& facts,
                                          const std::string& user) {
    return fill(tr("Send {0} to {1} (pid {2}, {3})? It {4}."),
                {std::string{info.title}, facts.comm, std::to_string(facts.pid), user, info.what});
}

/// The exit code of a sent signal: 0 when it did what was asked (or the process had ended anyway).
[[nodiscard]] takt::Status status_of(const processes::EndResult& result, CliContext& context) {
    if (result.done()) {
        return takt::Status::kOk;
    }
    if ((result.outcome == processes::EndOutcome::kStuck) || (result.outcome == processes::EndOutcome::kStillRunning)) {
        context.set_outcome(ExitCode::kPartial);
        return takt::Status::kOk;
    }
    if (result.outcome == processes::EndOutcome::kNotPermitted) {
        return takt::Status::kPermissionDenied;
    }
    return (result.outcome == processes::EndOutcome::kRefused) ? takt::Status::kInvalidArgument
                                                               : takt::Status::kNotFound;
}

/// Chooses the signal from the menu when it was not named, then asks before sending it (unless @p yes).
/// @return kOk with @p go set when it may be sent; otherwise nothing is sent: kOk with the outcome set (nothing chosen,
/// or no), or kInterrupted for Ctrl+C.
[[nodiscard]] takt::Status choose_and_confirm(CliContext& context, const takt::CommandOutput& out, const bool from_menu,
                                              const bool yes, const processes::EndFacts& facts, const std::string& user,
                                              processes::Signal& signal, bool& go) {
    go = false;
    Answer answer{Answer::kYes};
    if (from_menu) {
        answer = choose_signal(context, out, signal);
    }
    if ((answer == Answer::kYes) && !yes) {
        answer = confirm(signal_question(processes::signal_info(signal), facts, user), context, out);
    }
    if (answer == Answer::kCancelled) {
        return takt::Status::kInterrupted;
    }
    if (answer != Answer::kYes) {
        out.line((answer == Answer::kNoTerminal)
                     ? tr("nothing sent: run with --yes to send a signal without a terminal")
                     : tr("Nothing sent."));
        context.set_outcome(ExitCode::kAborted);
        return takt::Status::kOk;
    }
    go = true;
    return takt::Status::kOk;
}

/// `send-signal PID [--signal=NAME] [--yes]`: the process looked up and checked as End process checks it, the signal
/// chosen (from a menu on a terminal when not named), asked, sent, and what became of the process.
[[nodiscard]] takt::Status run_send_signal(CliContext& context, const takt::CommandArguments& arguments,
                                           const takt::CommandOutput& out) {
    const bool yes{arguments.has_flag("yes")};
    const auto named{arguments.option("signal")};
    const std::size_t known{(yes ? 1U : 0U) + (named.has_value() ? 1U : 0U) + 1U};
    const auto pid_text{arguments.positional(0U)};
    const takt::Result<std::uint32_t> pid{pid_text.has_value()
                                              ? takt::parse_unsigned<std::uint32_t>(takt::Span<const char>{
                                                    pid_text.value().data(), pid_text.value().size()})
                                              : takt::Result<std::uint32_t>::failure(takt::Status::kNotFound)};
    processes::Signal signal{processes::Signal::kTerm};
    const bool signal_ok{!named.has_value() || processes::parse_signal(named.value(), signal)};
    if (!pid.has_value() || (pid.value() == 0U) || (pid.value() > kMaxPid) || !signal_ok ||
        (known != arguments.tokens().size())) {
        context.error(std::string{
            tr("error: send-signal takes PID [--signal=term|int|hup|quit|kill|stop|cont|usr1|usr2] [--yes]")});
        return takt::Status::kInvalidArgument;
    }
    if (!named.has_value() && !context.terminal.input) {
        context.error(std::string{tr("error: send-signal: name the signal with --signal=NAME (no terminal to ask)")});
        return takt::Status::kInvalidArgument;
    }
    const platform::SystemRoots roots{};
    const std::int32_t target{static_cast<std::int32_t>(pid.value())};
    const bool root{::geteuid() == 0U};
    processes::EndFacts facts{};
    const Expected<platform::ProcessStat> stat{platform::read_process_stat(roots, target)};
    if (!stat.has_value() || !processes::read_end_facts(roots, target, ::getpid(), ::getuid(), root, facts)) {
        context.error(fill(tr("error: there is no process {0}"), {std::to_string(target)}));
        return takt::Status::kNotFound;
    }
    const std::string refused{processes::refusal(facts)};
    if (!refused.empty()) {
        context.error(
            fill(tr("error: process {0} ({1}) is not signalled: {2}"), {std::to_string(target), facts.comm, refused}));
        processes::EndFacts as_root{facts};
        as_root.root = true;
        if (!root && processes::refusal(as_root).empty()) {
            context.want_root(fill(tr("Process {0} belongs to another user."), {std::to_string(target)}));
        }
        return takt::Status::kInvalidArgument;
    }
    bool go{false};
    const takt::Status asked{
        choose_and_confirm(context, out, !named.has_value(), yes, facts, user_name(roots, facts.uid), signal, go)};
    if (!go) {
        return asked;
    }
    processes::EndContext end_context{};
    end_context.self_pid = ::getpid();
    end_context.self_uid = ::getuid();
    end_context.root = root;
    const processes::EndResult result{
        processes::send_signal(roots, end_context, target, stat.value().start_time_ticks, signal, kSignalGrace)};
    out.line(result.message);
    return status_of(result, context);
}

/// Rows of processes by default, the most, the longest interval, and the most samples of one watch (the bound of
/// its loop: more than three years at one a second).
constexpr std::size_t kDefaultTop{15U};
constexpr std::size_t kMaxTop{10000U};
constexpr std::uint32_t kMaxWatchSeconds{60U};
constexpr std::uint64_t kMaxWatchSamples{100000000U};
constexpr std::uint64_t kDefaultTicks{100U};

/// What `processes` reads from its options.
struct ProcessesOptions final {
    bool watch{false};
    bool json{false};
    processes::WatchSort sort{processes::WatchSort::kCpu};
    std::uint32_t seconds{1U};
    std::size_t top{kDefaultTop};
    std::uint64_t count{0U};  ///< --watch: samples to take; 0 until Ctrl+C
};

[[nodiscard]] bool read_processes_options(const CliContext& context, const takt::CommandArguments& arguments,
                                          ProcessesOptions& options) {
    options.watch = arguments.has_flag("watch");
    options.json = arguments.has_flag("json");
    const auto sort{arguments.option("sort")};
    const takt::Result<std::uint32_t> seconds{arguments.unsigned_option<std::uint32_t>("seconds", 1U)};
    const takt::Result<std::size_t> top{arguments.unsigned_option<std::size_t>("top", kDefaultTop)};
    const takt::Result<std::uint64_t> count{arguments.unsigned_option<std::uint64_t>("count", 0U)};
    const bool has_count{arguments.option("count").has_value()};
    const std::size_t known{(options.watch ? 1U : 0U) + (options.json ? 1U : 0U) + (sort.has_value() ? 1U : 0U) +
                            (arguments.option("seconds").has_value() ? 1U : 0U) +
                            (arguments.option("top").has_value() ? 1U : 0U) + (has_count ? 1U : 0U)};
    const bool sort_ok{!sort.has_value() || processes::parse_watch_sort(sort.value(), options.sort)};
    const bool valid{sort_ok && seconds.has_value() && (seconds.value() >= 1U) &&
                     (seconds.value() <= kMaxWatchSeconds) && top.has_value() && (top.value() >= 1U) &&
                     (top.value() <= kMaxTop) && count.has_value() && (count.value() <= kMaxWatchSamples) &&
                     (options.watch || !has_count) && (known == arguments.tokens().size())};
    if (!valid) {
        context.error(fill(tr("error: processes takes [--watch] [--sort=cpu|memory|io] [--seconds=1..{0}] "
                              "[--count=N] [--top=N] [--json] (--count with --watch only)"),
                           {std::to_string(kMaxWatchSeconds)}));
        return false;
    }
    options.seconds = seconds.value();
    options.top = top.value();
    options.count = count.value();
    return true;
}

/// `processes [--sort=...] [--seconds=N] [--top=N] [--json]`, and with --watch the same live: a sample every
/// interval until --count samples or Ctrl+C. On a terminal (without --json) the live screen is redrawn; otherwise
/// each sample is one line (one JSON line with --json), for a pipe or a log.
[[nodiscard]] takt::Status run_processes(CliContext& context, const takt::CommandArguments& arguments,
                                         const takt::CommandOutput& out) {
    ProcessesOptions choice{};
    if (!read_processes_options(context, arguments, choice)) {
        return takt::Status::kInvalidArgument;
    }
    const platform::SystemRoots roots{};
    processes::WatchOptions options{};
    options.sort = choice.sort;
    options.top = choice.top;
    Expected<std::vector<platform::Account>> accounts{platform::read_accounts(roots)};
    if (accounts.has_value()) {
        options.accounts = accounts.take();
    }
    const std::uint64_t ticks{platform::clock_ticks_per_second().value_or(kDefaultTicks)};
    const processes::SnapshotOptions snapshot_options{processes::watch_snapshot_options()};
    const bool redraw{choice.watch && context.terminal.output && !choice.json};
    std::uint64_t limit{1U};  // one measurement without --watch
    if (choice.watch) {
        limit = (choice.count == 0U) ? kMaxWatchSamples : choice.count;
    }
    processes::WatchHistory history{};
    if (redraw) {
        out.write(live_screen_start());
    }
    processes::Snapshot previous{processes::take_snapshot(roots, snapshot_options)};
    for (std::uint64_t taken{0U}; (taken < limit) && !context.cancelled(); ++taken) {
        wait_live(context, choice.seconds);
        if (context.cancelled()) {
            break;
        }
        processes::Snapshot now{processes::take_snapshot(roots, snapshot_options)};
        const processes::WatchSample sample{
            processes::watch_sample(previous, now, ticks, processes::read_loadavg(roots), core::wall_now(), options)};
        history.add(sample);
        if (choice.json) {
            out.line(processes::render_watch_json(sample, choice.watch));
        } else if (redraw) {
            out.write(live_frame(
                processes::render_watch_screen(sample, history, true, choice.seconds, context.terminal.width)));
        } else if (choice.watch) {
            out.line(processes::render_watch_line(sample));
        } else {
            out.write(processes::render_watch_screen(sample, history, false, choice.seconds, 0U));
        }
        previous = std::move(now);
    }
    if (redraw) {
        out.write(live_screen_end());
    }
    if (!choice.watch && context.cancelled()) {
        context.set_outcome(ExitCode::kCancelled);
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_processes_commands(CliContext& context) noexcept {
    const takt::Status listed{context.commands.add(
        "processes",
        tr("Shows the busiest processes and the machine's CPU, memory and load; --watch follows them live (changes "
           "nothing)"),
        tr("[--watch] [--sort=cpu|memory|io] [--seconds=N] [--count=N] [--top=N] [--json]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_processes(context, arguments, out);
        })};
    if (!takt::is_ok(listed)) {
        return listed;
    }
    const takt::Status status{context.commands.add(
        "send-signal",
        tr("Sends a signal you choose to a process: end, kill, pause, resume... (asks first; refuses the system's and "
           "your session's own)"),
        tr("PID [--signal=NAME] [--yes]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_send_signal(context, arguments, out);
        })};
    if (!takt::is_ok(status)) {
        return status;
    }
    return context.commands.add(
        "check-processes", tr("Looks for processes worth a look: heavy use, stuck, leftover, hiding (changes nothing)"),
        tr("[--seconds=N] [--json]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_check(context, arguments, out);
        });
}

}  // namespace house::cli
