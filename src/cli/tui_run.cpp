#include "cli/tui_run.hpp"

#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <utility>

#include "cli/all_commands.hpp"
#include "cli/cancel.hpp"
#include "cli/cli_context.hpp"
#include "cli/exit_codes.hpp"
#include "core/clock.hpp"
#include "core/text.hpp"
#include "takt/cli/command_line.hpp"
#include "takt/containers/span.hpp"
#include "takt/time/clock.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

/// As in main.cpp: room for every command, and for `clean --item=<id> ...` naming many items.
constexpr std::size_t kMaxCommands{64U};
constexpr std::size_t kMaxTokens{512U};
using Commands = takt::CommandLine<kMaxCommands, kMaxTokens>;

/// How often the watcher looks at bordwerk's CancelToken, and for how long at most (a command that runs longer than a
/// day can still be stopped by quitting, which ends the process).
constexpr std::chrono::milliseconds kWatchPeriod{50};
constexpr std::size_t kMaxWatchPolls{static_cast<std::size_t>(24U * 60U * 60U * 1000U / 50U)};

/// Copies bordwerk's CancelToken, and Housewerk's own cancel flag (SIGTERM, SIGHUP, SIGINT: bordwerk passes them on to
/// Housewerk's handler, cancel.hpp), into the atomic flag Housewerk's engine reads, until the run ends: bordwerk's
/// token keeps its flag private, and the engine takes a `const std::atomic<bool>*`.
class CancelBridge final {
public:
    CancelBridge(const bord::host::CancelToken& token, std::atomic<bool>& flag) noexcept
        : token_{&token}, flag_{&flag}, thread_{[this]() noexcept { watch(); }} {}
    ~CancelBridge() {
        {
            const std::scoped_lock lock{mutex_};
            done_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    CancelBridge(const CancelBridge&) = delete;
    CancelBridge& operator=(const CancelBridge&) = delete;
    CancelBridge(CancelBridge&&) = delete;
    CancelBridge& operator=(CancelBridge&&) = delete;

private:
    void watch() noexcept {
        std::unique_lock<std::mutex> lock{mutex_};
        for (std::size_t poll{0U}; (poll < kMaxWatchPolls) && !done_; ++poll) {
            if (token_->cancelled() || cancel_flag().load(std::memory_order_relaxed)) {
                flag_->store(true, std::memory_order_relaxed);
                break;
            }
            static_cast<void>(wake_.wait_for(lock, kWatchPeriod, [this]() noexcept { return done_; }));
        }
    }

    const bord::host::CancelToken* token_;
    std::atomic<bool>* flag_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool done_{false};
    std::thread thread_;  ///< last: started once the members it uses exist
};

/// "housewerk scan --group=safe": the command line a person would type for this run; a word with a space is quoted.
[[nodiscard]] std::string command_label(const std::string_view program, const std::string_view command,
                                        const std::vector<std::string>& tokens) {
    std::string label{program};
    label += ' ';
    label.append(command);
    for (const std::string& token : tokens) {
        label += ' ';
        if (token.find(' ') != std::string::npos) {
            label += '"';
            label += token;
            label += '"';
        } else {
            label += token;
        }
    }
    return label;
}

/// "0.4 s" under a minute, "2 min 5 s" from a minute on.
[[nodiscard]] std::string elapsed_text(const takt::Duration elapsed) {
    using Ms = std::chrono::milliseconds;
    constexpr Ms::rep kMsPerMinute{60000};
    const Ms::rep ms{std::chrono::duration_cast<Ms>(elapsed).count()};
    std::string text{};
    if (ms < kMsPerMinute) {
        const Ms::rep tenths{ms / 100};
        text = fill(tr("{0} s"), {std::to_string(tenths / 10) + "." + std::to_string(tenths % 10)});
    } else {
        const Ms::rep seconds{ms / 1000};
        text = fill(tr("{0} min {1} s"), {std::to_string(seconds / 60), std::to_string(seconds % 60)});
    }
    return text;
}

/// The line that says how a run of @p label ended.
void log_end(TuiLog& log, const std::string& label, const takt::Status status, const bool attention,
             const takt::Duration elapsed) {
    const std::string took{elapsed_text(elapsed)};
    if (status == takt::Status::kAlreadyRunning) {
        log.warn(fill(tr("{0}: not started, another Housewerk command is running"), {label}));
    } else if (status == takt::Status::kInterrupted) {
        log.warn(fill(tr("{0}: stopped after {1}"), {label, took}));
    } else if (takt::is_ok(status) && attention) {
        log.warn(fill(tr("{0}: finished in {1}; something needs attention (see its output)"), {label, took}));
    } else if (takt::is_ok(status)) {
        log.info(fill(tr("{0}: finished in {1}"), {label, took}));
    } else {
        log.error(fill(tr("{0}: failed after {1} ({2})"), {label, took, takt::to_string(status)}));
    }
}

/// run_cli_command() without the end's log line. @p attention: the command finished but chose exit code 1.
[[nodiscard]] takt::Status run_command(TuiShared& shared, const std::string_view command,
                                       const std::vector<std::string>& tokens, const bool person_confirmed,
                                       const bord::host::CancelToken& cancel, bord::host::Output& out,
                                       const std::string& label, bool& attention) noexcept {
    const std::unique_lock<std::mutex> running{shared.running, std::try_to_lock};
    if (!running.owns_lock()) {
        out.line(tr("Another Housewerk command is running: wait for it to finish, or cancel it."));
        return takt::Status::kAlreadyRunning;
    }
    shared.log.info(fill(tr("{0}: started"), {label}));

    LineSplitter results{out};
    LineSplitter errors{out};
    LineSplitter* const results_sink{&results};
    LineSplitter* const errors_sink{&errors};
    const takt::CommandOutput result_output{
        [results_sink](const std::string_view text) noexcept { results_sink->write(text); }};
    const takt::CommandOutput error_output{
        [errors_sink](const std::string_view text) noexcept { errors_sink->write(text); }};

    std::atomic<bool> cancelled{false};
    Commands commands{};
    CliContext context{commands, shared.light};
    context.terminal.input = false;   // bordwerk owns stdin: nothing may prompt
    context.terminal.output = false;  // nor draw progress over bordwerk's screen
    context.terminal.width = shared.width;
    context.person_confirmed = person_confirmed;
    context.cancel = &cancelled;
    context.errors = &error_output;
    bord::host::Output* const progress_out{&out};
    context.scan_progress = [progress_out](const std::size_t done, const std::size_t total) noexcept {
        const float ratio{(total == 0U) ? -1.0F : (static_cast<float>(done) / static_cast<float>(total))};
        progress_out->progress(ratio, fill(tr("Scanning {0}/{1}"), {std::to_string(done), std::to_string(total)}));
    };
    TuiShared* const shared_state{&shared};
    context.scan_finished = [shared_state](const std::uint64_t bytes, const std::size_t items) noexcept {
        shared_state->scan_bytes.store(bytes, std::memory_order_relaxed);
        shared_state->scan_items.store(static_cast<std::uint64_t>(items), std::memory_order_relaxed);
        shared_state->has_scan.store(true, std::memory_order_release);
    };

    takt::Status status{register_all_commands(context, shared.program_name)};
    const takt::Command* const found{takt::is_ok(status) ? commands.find(command) : nullptr};
    if (found == nullptr) {
        out.line(fill(tr("error: this program has no command \"{0}\""), {std::string{command}}));
        return takt::Status::kNotFound;
    }

    std::vector<std::string_view> words{};
    words.reserve(tokens.size());
    for (const std::string& token : tokens) {
        words.emplace_back(token);
    }
    const takt::CommandArguments arguments{takt::Span<const std::string_view>{words.data(), words.size()}};
    {
        const CancelBridge bridge{cancel, cancelled};
        status = found->handler(arguments, result_output);
    }
    results.flush();
    errors.flush();
    if (context.root_wanted && (::geteuid() != 0U)) {
        // Nothing may prompt over bordwerk: the way to root is to open the TUI itself as root.
        const std::string hint{
            fill(tr("{0} System > Run as root (sudo) opens the terminal UI as root; sudo asks for your password."),
                 {context.root_reason})};
        out.line(hint);
        shared.log.info(hint);
    }

    if (context.cancelled() || cancel.cancelled()) {
        status = takt::Status::kInterrupted;
    } else if (takt::is_ok(status) && context.has_outcome) {
        if (context.outcome == ExitCode::kPartial) {
            attention = true;
            out.line(tr("Finished with exit code 1: something needs attention (see the lines above)."));
        } else if (context.outcome == ExitCode::kAborted) {
            status = takt::Status::kInterrupted;
        } else if (context.outcome == ExitCode::kCancelled) {
            status = takt::Status::kInterrupted;
        } else {
            // kOk, or a code a check gives (kBadArguments is reported through the Status).
        }
    } else {
        // The command's Status decides.
    }
    return status;
}

}  // namespace

TuiLog::TuiLog() noexcept {
    // The limits are within LineInbox's, so this cannot fail; if it did, every line would be dropped and counted.
    static_cast<void>(inbox_.init(kCapacity, kMaxLineBytes));
}

void TuiLog::write(const bord::log::Level level, const std::string_view text) noexcept {
    static_cast<void>(inbox_.push(level, core::wall_now_ms(), text));  // a full inbox counts what it drops
}

void LineSplitter::write(const std::string_view text) noexcept {
    pending_.append(text);
    std::size_t start{0U};
    for (std::size_t guard{0U}; guard <= pending_.size(); ++guard) {
        const std::size_t end{pending_.find('\n', start)};
        if (end == std::string::npos) {
            break;
        }
        out_->line(std::string_view{pending_}.substr(start, end - start));
        start = end + 1U;
    }
    pending_.erase(0U, start);
}

void LineSplitter::flush() noexcept {
    if (!pending_.empty()) {
        out_->line(pending_);
        pending_.clear();
    }
}

takt::Status run_cli_command(TuiShared& shared, const std::string_view command, const std::vector<std::string>& tokens,
                             const bool person_confirmed, const bord::host::CancelToken& cancel,
                             bord::host::Output& out) noexcept {
    const std::string label{command_label(shared.program_name, command, tokens)};
    const takt::TimePoint start{takt::MonotonicClock::now()};
    bool attention{false};
    const takt::Status status{run_command(shared, command, tokens, person_confirmed, cancel, out, label, attention)};
    log_end(shared.log, label, status, attention, takt::MonotonicClock::now() - start);
    return status;
}

}  // namespace house::cli
