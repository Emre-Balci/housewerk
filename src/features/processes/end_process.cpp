#include "features/processes/end_process.hpp"

#include <sys/types.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <string_view>
#include <thread>
#include <utility>

#include "core/text.hpp"
#include "platform/proc.hpp"
#include "platform/process_handle.hpp"
#include "takt/protocol/text.hpp"

namespace house::processes {

using core::fill;
using core::tr;

namespace {

constexpr std::int32_t kInit{1};
constexpr std::int32_t kKernelThreadDaemon{2};
constexpr std::size_t kMaxAncestors{64U};
constexpr std::chrono::milliseconds kPollStep{50};
/// How long to watch a process after a signal that programs often handle (HUP, USR1, USR2).
constexpr std::chrono::milliseconds kShortWait{1000};

/// Display servers, session managers and the buses: ending them ends the user's session or the system's services.
constexpr std::array<std::string_view, 21U> kCriticalNames{
    "init",         "dbus-daemon", "Xorg",    "X",      "Xwayland", "Xvnc",     "gnome-shell", "gnome-session-b",
    "kwin_wayland", "kwin_x11",    "sway",    "weston", "mutter",   "Hyprland", "labwc",       "wayfire",
    "gdm",          "sddm",        "lightdm", "login",  "sshd"};
/// Prefix matches (the kernel cuts a name at 15 bytes: "dbus-broker-lau").
constexpr std::array<std::string_view, 4U> kCriticalPrefixes{"systemd", "dbus-broker", "gdm-", "lightdm-"};

[[nodiscard]] bool starts_with(const std::string_view text, const std::string_view prefix) noexcept {
    return (text.size() >= prefix.size()) && (text.substr(0U, prefix.size()) == prefix);
}

[[nodiscard]] bool is_critical_name(const std::string_view comm) noexcept {
    const bool named{std::any_of(kCriticalNames.begin(), kCriticalNames.end(),
                                 [comm](const std::string_view name) { return comm == name; })};
    return named || std::any_of(kCriticalPrefixes.begin(), kCriticalPrefixes.end(),
                                [comm](const std::string_view prefix) { return starts_with(comm, prefix); });
}

/// What /proc says about the process the user saw: the same one (start time), alive, a zombie or gone.
enum class Presence : std::uint8_t { kGone, kChanged, kZombie, kRunning, kStuck };

[[nodiscard]] Presence presence(const platform::SystemRoots& roots, const std::int32_t pid,
                                const std::uint64_t start_ticks) {
    const Expected<platform::ProcessStat> stat{platform::read_process_stat(roots, pid)};
    if (!stat.has_value()) {
        return Presence::kGone;
    }
    if (stat.value().start_time_ticks != start_ticks) {
        return Presence::kChanged;
    }
    if ((stat.value().state == 'Z') || (stat.value().state == 'X')) {
        return Presence::kZombie;
    }
    return (stat.value().state == 'D') ? Presence::kStuck : Presence::kRunning;
}

/// Polls until the process is gone or a zombie (ended, waiting for its parent), at most @p grace.
[[nodiscard]] Presence wait_for_end(const platform::SystemRoots& roots, const std::int32_t pid,
                                    const std::uint64_t start_ticks, const std::chrono::milliseconds grace) {
    const std::int64_t steps{(grace / kPollStep) + 1};
    Presence now{presence(roots, pid, start_ticks)};
    for (std::int64_t step{0}; (step < steps) && ((now == Presence::kRunning) || (now == Presence::kStuck)); ++step) {
        std::this_thread::sleep_for(kPollStep);
        now = presence(roots, pid, start_ticks);
    }
    return now;
}

[[nodiscard]] bool has_ended(const Presence presence) noexcept {
    return (presence == Presence::kGone) || (presence == Presence::kChanged) || (presence == Presence::kZombie);
}

}  // namespace

std::string refusal(const EndFacts& facts) {
    if (facts.pid <= 0) {
        return std::string{tr("This is not a process.")};
    }
    if (facts.pid == kInit) {
        return std::string{
            tr("Process 1 starts and supervises every other process: ending it would bring the system down.")};
    }
    if (facts.kernel_thread || (facts.pid == kKernelThreadDaemon)) {
        return std::string{tr("This is a kernel thread: it is part of the kernel and cannot be ended.")};
    }
    if (facts.pid == facts.self_pid) {
        return std::string{tr("This is Housewerk itself.")};
    }
    if (facts.pid == facts.self_session) {
        return std::string{tr("This is the shell or login Housewerk was started from (the leader of its session).")};
    }
    for (const AncestorFacts& ancestor : facts.ancestors) {
        if (ancestor.pid == facts.pid) {
            return fill(
                tr("This started Housewerk ({0}): signalling it could end Housewerk or the connection it runs over."),
                {ancestor.comm});
        }
    }
    if (is_critical_name(facts.comm)) {
        return fill(tr("'{0}' is part of the system or of your session (the service manager, the message bus, the "
                       "display server or the login): ending it would log you out or stop services. Stop a service "
                       "with systemctl instead."),
                    {facts.comm});
    }
    if (!facts.root && (facts.uid != facts.self_uid)) {
        return std::string{tr("This process belongs to another user: only root may end it.")};
    }
    return std::string{};
}

bool read_end_facts(const platform::SystemRoots& roots, const std::int32_t pid, const std::int32_t self_pid,
                    const std::uint32_t self_uid, const bool root, EndFacts& facts) {
    const Expected<platform::ProcessStat> stat{platform::read_process_stat(roots, pid)};
    const Expected<platform::ProcessStatus> status{platform::read_process_status(roots, pid)};
    if (!stat.has_value() || !status.has_value()) {
        return false;
    }
    EndFacts result{};
    result.pid = pid;
    result.uid = status.value().real_uid;
    result.comm = stat.value().comm;
    result.kernel_thread = (pid == kKernelThreadDaemon) || (stat.value().ppid == kKernelThreadDaemon) || (pid == 0);
    result.self_pid = self_pid;
    result.self_uid = self_uid;
    result.root = root;
    const Expected<platform::ProcessStat> self{platform::read_process_stat(roots, self_pid)};
    std::int32_t next{0};
    if (self.has_value()) {
        result.self_session = self.value().session;
        next = self.value().ppid;
    }
    for (std::size_t depth{0U}; (depth < kMaxAncestors) && (next > 0); ++depth) {
        const Expected<platform::ProcessStat> parent{platform::read_process_stat(roots, next)};
        if (!parent.has_value()) {
            break;
        }
        result.ancestors.push_back(AncestorFacts{next, parent.value().comm});
        next = parent.value().ppid;
    }
    facts = std::move(result);
    return true;
}

namespace {

/// The checks before any signal: the program the person saw (its start time), still running, not refused, and
/// pinned by a pidfd where the kernel has them. @return true when it may be signalled (@p opened: open()'s answer);
/// otherwise @p result says why and nothing was sent.
[[nodiscard]] bool prepare(const platform::SystemRoots& roots, const EndContext& context, const std::int32_t pid,
                           const std::uint64_t start_ticks, platform::ProcessHandle& handle, EndFacts& facts,
                           int& opened, EndResult& result) {
    const Presence before{presence(roots, pid, start_ticks)};
    if (before == Presence::kChanged) {
        result.outcome = EndOutcome::kChanged;
        result.message = fill(tr("Process {0} is not the program you looked at: its number now belongs to another one. "
                                 "Nothing was sent."),
                              {std::to_string(pid)});
        return false;
    }
    if ((before == Presence::kGone) || (before == Presence::kZombie) ||
        !read_end_facts(roots, pid, context.self_pid, context.self_uid, context.root, facts)) {
        result.outcome = EndOutcome::kAlreadyGone;
        result.message = fill(tr("Process {0} had already ended."), {std::to_string(pid)});
        return false;
    }
    const std::string why{refusal(facts)};
    if (!why.empty()) {
        result.outcome = EndOutcome::kRefused;
        result.message = why;
        return false;
    }
    // Pin the process before the last check: from here a reused number cannot redirect the signals (pidfd kernels).
    opened = handle.open(pid);
    const Presence pinned{presence(roots, pid, start_ticks)};
    if (pinned == Presence::kChanged) {
        result.outcome = EndOutcome::kChanged;
        result.message = fill(tr("Process {0} is not the program you looked at: its number now belongs to another one. "
                                 "Nothing was sent."),
                              {std::to_string(pid)});
        return false;
    }
    if ((opened == ESRCH) || has_ended(pinned)) {
        result.outcome = EndOutcome::kAlreadyGone;
        result.message = fill(tr("Process {0} had already ended. Nothing was sent."), {std::to_string(pid)});
        return false;
    }
    return true;
}

/// The outcome of a signal that could not be sent (@p error: its errno).
[[nodiscard]] EndResult not_sent(const std::int32_t pid, const int error) {
    EndResult result{};
    if (error == ESRCH) {
        result.outcome = EndOutcome::kAlreadyGone;
        result.message = fill(tr("Process {0} had already ended."), {std::to_string(pid)});
    } else {
        result.outcome = EndOutcome::kNotPermitted;
        result.message = fill(tr("The system did not allow signalling process {0}."), {std::to_string(pid)});
    }
    return result;
}

/// Whether the process is stopped (T, t) now, or ended.
[[nodiscard]] bool is_stopped(const platform::SystemRoots& roots, const std::int32_t pid) {
    const Expected<platform::ProcessStat> stat{platform::read_process_stat(roots, pid)};
    return stat.has_value() && ((stat.value().state == 'T') || (stat.value().state == 't'));
}

/// Polls up to @p grace until the process is (or is no longer, @p wanted false) stopped. @return what it is then.
[[nodiscard]] bool wait_for_stopped(const platform::SystemRoots& roots, const std::int32_t pid, const bool wanted,
                                    const std::chrono::milliseconds grace) {
    const std::int64_t steps{(grace / kPollStep) + 1};
    bool now{is_stopped(roots, pid)};
    for (std::int64_t step{0}; (step < steps) && (now != wanted); ++step) {
        std::this_thread::sleep_for(kPollStep);
        now = is_stopped(roots, pid);
    }
    return now;
}

/// After STOP or CONT: paused, or running again.
[[nodiscard]] EndResult after_stop_or_continue(const platform::SystemRoots& roots, const std::int32_t pid,
                                               const std::string& comm, const bool stop,
                                               const std::chrono::milliseconds grace) {
    EndResult result{};
    const bool stopped{wait_for_stopped(roots, pid, stop, grace)};
    if (stop && stopped) {
        result.outcome = EndOutcome::kStopped;
        result.message = fill(tr("Process {0} ({1}) is paused (SIGSTOP): it uses no CPU and does nothing until SIGCONT "
                                 "resumes it. Its connections may time out meanwhile."),
                              {std::to_string(pid), comm});
    } else if (!stop && !stopped) {
        result.outcome = EndOutcome::kResumed;
        result.message = fill(tr("Process {0} ({1}) runs again (SIGCONT)."), {std::to_string(pid), comm});
    } else {
        result.outcome = EndOutcome::kSent;
        result.message = fill(stop ? tr("SIGSTOP was sent to process {0} ({1}), but it does not show as paused yet.")
                                   : tr("SIGCONT was sent to process {0} ({1}), but it still shows as paused (a "
                                        "debugger may hold it)."),
                              {std::to_string(pid), comm});
    }
    return result;
}

/// After a signal that may end a process: ended, or still running and why that can be.
[[nodiscard]] EndResult after_signal(const platform::SystemRoots& roots, const std::int32_t pid,
                                     const std::uint64_t start_ticks, const std::string& comm, const SignalInfo& info,
                                     const std::chrono::milliseconds grace) {
    EndResult result{};
    const Presence now{wait_for_end(roots, pid, start_ticks, grace)};
    const std::string number{std::to_string(pid)};
    const std::string title{info.title};
    if (has_ended(now)) {
        result.outcome = EndOutcome::kEnded;
        result.message = fill(tr("Process {0} ({1}) ended after {2}."), {number, comm, title});
    } else if ((info.signal == Signal::kKill) && (now == Presence::kStuck)) {
        result.outcome = EndOutcome::kStuck;
        result.message = fill(tr("Process {0} ({1}) is stuck in uninterruptible sleep (state D, usually waiting for a "
                                 "disk or network share): not even SIGKILL works until the kernel's wait returns."),
                              {number, comm});
    } else if (info.signal == Signal::kKill) {
        result.outcome = EndOutcome::kStillRunning;
        result.message = fill(tr("Process {0} ({1}) still runs after SIGKILL. It may need a moment more; look again."),
                              {number, comm});
    } else {
        result.outcome = EndOutcome::kSent;
        result.message = fill(tr("{2} was sent to process {0} ({1}), which still runs: it handled the signal in its "
                                 "own way (as many daemons reload their settings on SIGHUP), ignored it, or needs "
                                 "longer. SIGKILL ends it for sure."),
                              {number, comm, title});
    }
    return result;
}

/// A short wait for signals that programs often handle without ending.
[[nodiscard]] std::chrono::milliseconds wait_for(const Signal signal, const std::chrono::milliseconds grace) {
    const bool handled_often{(signal == Signal::kHup) || (signal == Signal::kUsr1) || (signal == Signal::kUsr2)};
    return handled_often ? std::min(grace, kShortWait) : grace;
}

}  // namespace

EndResult end_process(const platform::SystemRoots& roots, const EndContext& context, const std::int32_t pid,
                      const std::uint64_t start_ticks, const std::chrono::milliseconds grace) {
    EndResult result{};
    platform::ProcessHandle handle{};
    EndFacts facts{};
    int opened{0};
    if (!prepare(roots, context, pid, start_ticks, handle, facts, opened, result)) {
        return result;
    }
    const int term{(opened == 0) ? handle.signal(SIGTERM) : opened};
    if (term != 0) {
        if (term == ESRCH) {
            result.outcome = EndOutcome::kAlreadyGone;
            result.message = fill(tr("Process {0} had already ended."), {std::to_string(pid)});
        } else {
            result.outcome = EndOutcome::kNotPermitted;
            result.message = fill(tr("The system did not allow ending process {0}."), {std::to_string(pid)});
        }
        return result;
    }
    Presence now{wait_for_end(roots, pid, start_ticks, grace)};
    if (has_ended(now)) {
        result.outcome = EndOutcome::kEnded;
        result.message = fill(tr("Process {0} ({1}) ended after SIGTERM."), {std::to_string(pid), facts.comm});
        return result;
    }
    // It ignored or is slow to handle SIGTERM (its own cleanup may be unfinished: unsaved work is lost).
    static_cast<void>(handle.signal(SIGKILL));
    now = wait_for_end(roots, pid, start_ticks, grace);
    if (has_ended(now)) {
        result.outcome = EndOutcome::kEndedAfterKill;
        result.message = fill(tr("Process {0} ({1}) did not react to SIGTERM and was ended by SIGKILL: it could not "
                                 "clean up."),
                              {std::to_string(pid), facts.comm});
    } else if (now == Presence::kStuck) {
        result.outcome = EndOutcome::kStuck;
        result.message = fill(tr("Process {0} ({1}) is stuck in uninterruptible sleep (state D, usually waiting for a "
                                 "disk or network share): not even SIGKILL works until the kernel's wait returns."),
                              {std::to_string(pid), facts.comm});
    } else {
        result.outcome = EndOutcome::kStillRunning;
        result.message = fill(tr("Process {0} ({1}) still runs after SIGKILL. It may need a moment more; look again."),
                              {std::to_string(pid), facts.comm});
    }
    return result;
}

std::vector<SignalInfo> signal_infos() {
    return {
        {Signal::kTerm, SIGTERM, "term", "SIGTERM",
         std::string{tr("asks it to end: it can save and clean up first (what End process sends first)")}},
        {Signal::kInt, SIGINT, "int", "SIGINT", std::string{tr("as Ctrl+C at its terminal: most programs stop")}},
        {Signal::kHup, SIGHUP, "hup", "SIGHUP",
         std::string{tr("hang up: many daemons reload their settings; other programs end")}},
        {Signal::kQuit, SIGQUIT, "quit", "SIGQUIT", std::string{tr("ends it and may leave a core dump for debugging")}},
        {Signal::kKill, SIGKILL, "kill", "SIGKILL",
         std::string{tr("ends it at once: it cannot refuse, and loses what it did not save")}},
        {Signal::kStop, SIGSTOP, "stop", "SIGSTOP",
         std::string{tr("pauses it: no CPU until SIGCONT; its connections may time out")}},
        {Signal::kCont, SIGCONT, "cont", "SIGCONT", std::string{tr("resumes a paused process")}},
        {Signal::kUsr1, SIGUSR1, "usr1", "SIGUSR1",
         std::string{tr("the program decides (dd prints its progress); a program that does not handle it ends")}},
        {Signal::kUsr2, SIGUSR2, "usr2", "SIGUSR2",
         std::string{tr("the program decides; a program that does not handle it ends")}},
    };
}

SignalInfo signal_info(const Signal signal) {
    const std::vector<SignalInfo> infos{signal_infos()};
    const auto found{
        std::find_if(infos.begin(), infos.end(), [signal](const SignalInfo& info) { return info.signal == signal; })};
    return (found != infos.end()) ? *found : infos.front();
}

bool parse_signal(const std::string_view text, Signal& signal) noexcept {
    std::string word{};
    for (const char character : text) {
        word += ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
    }
    if ((word.size() > 3U) && (word.compare(0U, 3U, "sig") == 0)) {
        word.erase(0U, 3U);
    }
    const takt::Result<std::uint32_t> number{
        takt::parse_unsigned<std::uint32_t>(takt::Span<const char>{word.data(), word.size()})};
    for (const SignalInfo& info : signal_infos()) {
        const bool numbered{number.has_value() && (number.value() == static_cast<std::uint32_t>(info.number))};
        if ((word == info.name) || numbered) {
            signal = info.signal;
            return true;
        }
    }
    return false;
}

EndResult send_signal(const platform::SystemRoots& roots, const EndContext& context, const std::int32_t pid,
                      const std::uint64_t start_ticks, const Signal signal, const std::chrono::milliseconds grace) {
    EndResult result{};
    platform::ProcessHandle handle{};
    EndFacts facts{};
    int opened{0};
    if (!prepare(roots, context, pid, start_ticks, handle, facts, opened, result)) {
        return result;
    }
    const SignalInfo info{signal_info(signal)};
    const int sent{(opened == 0) ? handle.signal(info.number) : opened};
    if (sent != 0) {
        return not_sent(pid, sent);
    }
    if ((signal == Signal::kStop) || (signal == Signal::kCont)) {
        return after_stop_or_continue(roots, pid, facts.comm, signal == Signal::kStop, grace);
    }
    return after_signal(roots, pid, start_ticks, facts.comm, info, wait_for(signal, grace));
}

}  // namespace house::processes
