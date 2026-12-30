/// @file tui_run.hpp
/// @brief Runs one command of the command line for `housewerk tui`: on a bordwerk worker thread, with its own command
///        registry and context, its text sent to bordwerk's Output, and bordwerk's Cancel reaching the engine.
///
/// Each run builds a fresh command registry and CliContext, so that what one command sets on its context (the exit
/// code beyond its Status, the progress hooks) never reaches another. The context says that no person answers on
/// stdin and that stdout is not a terminal: no command prompts or draws over bordwerk's screen, and `clean` cleans only
/// with --yes, which the TUI passes after bordwerk asked the person (docs/ARCHITECTURE.md, 8.1). Only one command runs at a
/// time.

#ifndef HOUSE_CLI_TUI_RUN_HPP
#define HOUSE_CLI_TUI_RUN_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "bord/host/command.hpp"
#include "bord/log/inbox.hpp"
#include "bord/log/level.hpp"
#include "core/store/servers.hpp"
#include "takt/core/status.hpp"

namespace bord::app {
class App;
}  // namespace bord::app

namespace house::cli {

/// The TUI's own lines in bordwerk's log panel: how this run was set up, and when each command started and how it
/// ended. The commands' output reaches the panel through bordwerk's Output; these lines say what Housewerk did around
/// it. Any thread writes (not real-time: the inbox locks); bordwerk drains inbox() each frame (bord::log::log_source(),
/// tui_command.cpp).
class TuiLog final {
public:
    /// Lines waiting for bordwerk (more are dropped and counted, and the panel shows the count), and the longest line
    /// in bytes (longer ones are cut).
    static constexpr std::size_t kCapacity{256U};
    static constexpr std::size_t kMaxLineBytes{1024U};

    TuiLog() noexcept;
    ~TuiLog() = default;
    TuiLog(const TuiLog&) = delete;
    TuiLog& operator=(const TuiLog&) = delete;
    TuiLog(TuiLog&&) = delete;
    TuiLog& operator=(TuiLog&&) = delete;

    void info(std::string_view text) noexcept {
        write(bord::log::Level::kInfo, text);
    }
    void warn(std::string_view text) noexcept {
        write(bord::log::Level::kWarn, text);
    }
    void error(std::string_view text) noexcept {
        write(bord::log::Level::kError, text);
    }
    /// Queues @p text with @p level, stamped with core::wall_now_ms().
    void write(bord::log::Level level, std::string_view text) noexcept;

    [[nodiscard]] bord::log::LineInbox& inbox() noexcept {
        return inbox_;
    }

private:
    bord::log::LineInbox inbox_{};
};

/// What every run of one `housewerk tui` shares. Lives as long as bordwerk runs.
struct TuiShared final {
    std::string_view program_name{"housewerk"};  ///< a string literal (the command registry keeps the view)
    bool light{false};
    std::uint32_t width{0U};  ///< columns tables may use; 0: not cut
    /// Held while a command runs: Housewerk's commands open their own sessions and write the history and the log, and
    /// two cleans at once would plan against each other's changes.
    std::mutex running{};
    /// The total of the last scan run in this TUI (the "Reclaimable" metric).
    std::atomic<bool> has_scan{false};
    std::atomic<std::uint64_t> scan_bytes{0U};
    std::atomic<std::uint64_t> scan_items{0U};
    /// The lines run_cli_command() and log_tui_setup() write for bordwerk's log panel.
    TuiLog log{};
    /// The running App, for "Connect to a server" to end it (App::request_quit(), any thread); null outside a run.
    std::atomic<bord::app::App*> app{nullptr};
    /// The server "Connect to a server" asked for: the TUI ends, `ssh -t` opens the server's TUI, then the TUI comes
    /// back (tui_command.cpp).
    std::mutex connect_mutex{};
    bool connect_requested{false};
    core::RemoteHost connect_to{};
    /// "Run as root (sudo)" asked for: the TUI ends, `sudo -- housewerk tui` runs in this terminal (sudo asks for the
    /// password there, never through bordwerk), then this TUI comes back (tui_command.cpp). Under connect_mutex.
    bool sudo_requested{false};
    /// "Edit (Housewerk)" asked for on a file of the file manager: the TUI ends, Housewerk's editor opens the file in
    /// this terminal, then this TUI comes back (tui_command.cpp). Under connect_mutex.
    bool edit_requested{false};
    std::string edit_path{};
};

/// Splits text written in pieces into lines (without the '\n'): used for the commands' output.
class LineSplitter final {
public:
    explicit LineSplitter(bord::host::Output& out) noexcept : out_{&out} {}
    /// Adds @p text; every complete line goes to the Output.
    void write(std::string_view text) noexcept;
    /// Sends what is left after the last '\n'.
    void flush() noexcept;

private:
    bord::host::Output* out_;
    std::string pending_{};
};

/// Runs the command @p command of the command line with @p tokens (e.g. {"--group=safe", "--yes"}), as `housewerk
/// <command> <tokens...>` would on a non-interactive terminal, writing its results and its errors to @p out.
/// @return the command's Status; kInterrupted when @p cancel was set; kAlreadyRunning when another command of this
///         TUI is running (nothing was run); kNotFound when the program has no such command (a bug).
/// When the command chose an exit code beyond its Status (some items need attention), a line says so and the
/// Status stays kOk. @p person_confirmed: bordwerk asked the person before this run (CliContext::person_confirmed);
/// only for commands registered with `confirm = true`. The command line, its start and its end (how long it took, and
/// whether it finished, needs attention, was cancelled, refused or failed) go to shared.log.
[[nodiscard]] takt::Status run_cli_command(TuiShared& shared, std::string_view command,
                                           const std::vector<std::string>& tokens, bool person_confirmed,
                                           const bord::host::CancelToken& cancel, bord::host::Output& out) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_TUI_RUN_HPP
