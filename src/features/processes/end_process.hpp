/// @file end_process.hpp
/// @brief "End process..." and "Send a signal" (docs/FEATURES.md, 7): which processes may be signalled, ending
///        one (SIGTERM, a wait, then SIGKILL), and sending one chosen signal: the window, `send-signal`, the TUI.
///
/// `refusal` is a pure function over facts, so tests decide the facts. `end_process` reads the facts again at the
/// moment of ending (the process list the user looked at may be old) and refuses a process whose start time changed:
/// its pid was reused by another program.

#ifndef HOUSE_FEATURES_PROCESSES_END_PROCESS_HPP
#define HOUSE_FEATURES_PROCESSES_END_PROCESS_HPP

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/system_roots.hpp"

namespace house::processes {

/// One process of the chain above this program.
struct AncestorFacts final {
    std::int32_t pid{0};
    std::string comm;
};

/// What decides whether a process may be ended.
struct EndFacts final {
    std::int32_t pid{0};
    std::uint32_t uid{0};  ///< the real user of the process
    std::string comm;
    bool kernel_thread{false};
    std::int32_t self_pid{0};  ///< the program that would end it
    std::uint32_t self_uid{0};
    bool root{false};
    std::int32_t self_session{0};          ///< its session's leader is the shell or sshd it was started from
    std::vector<AncestorFacts> ancestors;  ///< self's parent, its parent... up to pid 1
};

/// @return why @p facts.pid must not be ended, as a sentence; empty when it may be.
[[nodiscard]] std::string refusal(const EndFacts& facts);

/// Reads the facts of @p pid and of this program's parent chain. @return false (and @p facts untouched) when @p pid
/// is gone or unreadable.
[[nodiscard]] bool read_end_facts(const platform::SystemRoots& roots, std::int32_t pid, std::int32_t self_pid,
                                  std::uint32_t self_uid, bool root, EndFacts& facts);

enum class EndOutcome : std::uint8_t {
    kEnded,           ///< ended after SIGTERM
    kEndedAfterKill,  ///< did not react to SIGTERM; SIGKILL ended it
    kAlreadyGone,     ///< it had ended before
    kRefused,         ///< see refusal(); nothing was sent
    kChanged,         ///< the pid now belongs to another program; nothing was sent
    kNotPermitted,    ///< the system refused the signal
    kStuck,           ///< in uninterruptible sleep (D): it ends when the kernel's wait ends
    kStillRunning,    ///< it survived SIGKILL for the wait
    kSent,            ///< send_signal(): delivered, and the process still runs (it handled or ignored the signal)
    kStopped,         ///< send_signal(SIGSTOP): it is paused
    kResumed,         ///< send_signal(SIGCONT): it runs again
};

struct EndResult final {
    EndOutcome outcome{EndOutcome::kRefused};
    std::string message;  ///< an honest sentence
    [[nodiscard]] bool ended() const noexcept {
        return (outcome == EndOutcome::kEnded) || (outcome == EndOutcome::kEndedAfterKill) ||
               (outcome == EndOutcome::kAlreadyGone);
    }
    /// The signal was delivered (or the process had ended anyway): what was asked happened.
    [[nodiscard]] bool done() const noexcept {
        return ended() || (outcome == EndOutcome::kSent) || (outcome == EndOutcome::kStopped) ||
               (outcome == EndOutcome::kResumed);
    }
};

/// The signals a person may choose to send, in the order they are offered.
enum class Signal : std::uint8_t { kTerm, kInt, kHup, kQuit, kKill, kStop, kCont, kUsr1, kUsr2 };

struct SignalInfo final {
    Signal signal{Signal::kTerm};
    int number{0};           ///< SIGTERM...
    std::string_view name;   ///< "term": the command line's word
    std::string_view title;  ///< "SIGTERM"
    std::string what;        ///< what it does to a process, honestly
};

/// @return every signal of Signal, in its order.
[[nodiscard]] std::vector<SignalInfo> signal_infos();
/// @return the signal named @p text: "term", "TERM", "SIGTERM" or its number ("15"); false for any other.
[[nodiscard]] bool parse_signal(std::string_view text, Signal& signal) noexcept;
[[nodiscard]] SignalInfo signal_info(Signal signal);

struct EndContext final {
    std::int32_t self_pid{0};
    std::uint32_t self_uid{0};
    bool root{false};
};

/// Ends @p pid, whose start time (clock ticks since boot, ProcessFacts::start_ticks) the user saw: SIGTERM, wait up
/// to @p grace for it to end, then SIGKILL and wait up to @p grace again.
[[nodiscard]] EndResult end_process(const platform::SystemRoots& roots, const EndContext& context, std::int32_t pid,
                                    std::uint64_t start_ticks, std::chrono::milliseconds grace);

/// Sends @p signal to @p pid, whose start time the person saw, after the same checks as end_process() (refusal(),
/// the same program, pinned by a pidfd where the kernel has them). Then, for STOP and CONT, whether it paused or runs
/// again; for the others, whether it ended within @p grace (one second at most for HUP, USR1 and USR2, which programs
/// often handle).
[[nodiscard]] EndResult send_signal(const platform::SystemRoots& roots, const EndContext& context, std::int32_t pid,
                                    std::uint64_t start_ticks, Signal signal, std::chrono::milliseconds grace);

}  // namespace house::processes

#endif  // HOUSE_FEATURES_PROCESSES_END_PROCESS_HPP
