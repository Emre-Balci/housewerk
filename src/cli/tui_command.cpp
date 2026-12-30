// `housewerk tui`: bordwerk's full-screen front end over the commands of the command line (tui_host.cpp).

#include "cli/tui_command.hpp"

#include <unistd.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "bord/app/app.hpp"
#include "bord/host/registry.hpp"
#include "bord/log/source.hpp"
#include "bord/term/terminal.hpp"
#include "cli/all_commands.hpp"
#include "cli/cancel.hpp"
#include "cli/elevate.hpp"
#include "cli/tui_host.hpp"
#include "cli/tui_run.hpp"
#include "core/store/atomic_file.hpp"
#include "core/store/servers.hpp"
#include "core/text.hpp"
#include "features/editor/editor_cli.hpp"
#include "platform/interactive.hpp"
#include "platform/output.hpp"
#include "platform/spawn.hpp"
#include "takt/cli/command_line.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

/// Columns bordwerk's frame takes from the terminal around a command's output.
constexpr std::uint32_t kFrameColumns{4U};
/// As in main.cpp.
constexpr std::size_t kMaxCommands{64U};
constexpr std::size_t kMaxTokens{512U};
/// Connections to servers in one `housewerk tui`: the bound of its loop.
constexpr std::size_t kMaxConnections{10000U};
/// Bytes read while waiting for Enter.
constexpr std::size_t kMaxEnterBytes{4096U};

/// Without a terminal there is nothing to draw on: the plain command line's list of commands instead.
void write_help(const CliContext& context, const std::string_view program_name, const takt::CommandOutput& out) {
    takt::CommandLine<kMaxCommands, kMaxTokens> commands{};
    CliContext listing{commands, context.light};
    if (takt::is_ok(register_all_commands(listing, program_name))) {
        static_cast<void>(commands.execute(std::string_view{"help"}, out));
    }
}

/// One run of bordwerk: builds the registry and the App on the real terminal and runs it until it quits. @p connect and
/// @p host: "Connect to a server" ended it. @p sudo: "Run as root (sudo)" ended it. @p edit: "Edit (Housewerk)" ended
/// it (the file; empty otherwise); the file it held on entry is the one just edited, whose folder this run opens in.
/// @return as bord::app::run(), with its errors already written.
[[nodiscard]] takt::Status run_deck_once(CliContext& context, const std::string_view program_name,
                                         const TuiSetup& setup, const std::string& back_note,
                                         const takt::CommandOutput& out, core::RemoteHost& host, bool& connect,
                                         bool& sudo, std::string& edit) {
    TuiShared shared{};
    shared.program_name = program_name;
    shared.light = context.light;
    shared.width = (context.terminal.width > kFrameColumns) ? (context.terminal.width - kFrameColumns) : 0U;
    bord::host::Registry registry{"Housewerk", std::string{tr("Find what fills your disks, clean what you choose")}};
    takt::Status status{build_tui_registry(shared, setup, registry)};
    if (!takt::is_ok(status)) {
        context.error(
            fill(std::string{tr("error: the terminal UI could not be set up: {0}")}, {takt::to_string(status)}));
        return takt::Status::kSystemError;
    }

    // bordwerk's file manager copies, moves and deletes (to the trash) with bordwerk's own code: careful (no links
    // followed, no file system crossed) but without Housewerk's protected paths. As root it is read-only, so nothing is
    // deleted as root that did not go through the engine's guards (tui_app_options()).
    bord::app::AppOptions options{tui_app_options(setup)};
    // bordwerk's log panel shows the commands' output; Housewerk adds what it did around them (TuiLog).
    options.log_sources.push_back(bord::log::log_source(shared.log.inbox()));
    log_tui_setup(setup, shared.log);
    if (!back_note.empty()) {
        shared.log.info(back_note);
    }
    {
        // As bord::app::run(), with the App reachable for "Connect to a server" (App::request_quit()).
        bord::term::Terminal terminal{};
        bord::app::App app{registry, terminal, std::move(options)};
        if (!edit.empty()) {
            open_at_edited_file(app, edit);
        }
        shared.app.store(&app);
        status = app.run();
        shared.app.store(nullptr);
    }
    if (status == takt::Status::kNotSupported) {
        context.error(
            std::string{tr("error: this terminal cannot run the terminal UI; every command below works without it:")});
        write_help(context, program_name, out);
        return takt::Status::kInvalidArgument;
    }
    if (status == takt::Status::kInterrupted) {
        // SIGTERM, SIGHUP or SIGINT: bordwerk quit as if the user had, and passed the signal on to Housewerk's cancel
        // handler, so the exit code is 4 (cancelled), as for any command stopped that way.
        return status;
    }
    if (!takt::is_ok(status)) {
        context.error(fill(std::string{tr("error: the terminal UI stopped: {0}")}, {takt::to_string(status)}));
        return status;
    }
    const std::scoped_lock lock{shared.connect_mutex};
    connect = shared.connect_requested;
    host = shared.connect_to;
    sudo = shared.sudo_requested;
    edit = shared.edit_requested ? shared.edit_path : std::string{};
    return status;
}

/// Waits for Enter (or the end of the input), so ssh's last words stay on the screen until they are read.
void wait_for_enter() noexcept {
    std::array<char, 1U> byte{};
    for (std::size_t read{0U}; read < kMaxEnterBytes; ++read) {
        const ssize_t got{::read(STDIN_FILENO, byte.data(), byte.size())};
        if ((got <= 0) || (byte[0] == '\n') || (byte[0] == '\r')) {
            break;
        }
    }
}

/// Runs `ssh -t <host> [sudo] housewerk tui` in this terminal (bordwerk has given it back) and remembers @p host.
/// @return the line for the next TUI's log: how the connection ended.
[[nodiscard]] std::string hand_terminal_to(const core::RemoteHost& host, TuiSetup& setup,
                                           const takt::CommandOutput& out) {
    if (!setup.servers_file.empty()) {
        core::remember_host(setup.recent, host);
        static_cast<void>(core::write_hosts(setup.servers_file, setup.recent));
    }
    const std::vector<std::string> arguments{remote_tui_arguments(host)};
    std::string shown{};
    for (const std::string& argument : arguments) {
        shown += shown.empty() ? argument : " " + argument;
    }
    out.line(fill(tr("Connecting: {0}"), {shown}));
    Expected<int> ended{Expected<int>::failure(takt::Status::kNotFound)};
    {
        const IgnoreInterrupts interrupts{};
        ended = platform::run_interactive(arguments);
    }
    if (!ended.has_value()) {
        out.line(fill(tr("ssh could not be started ({0}): is OpenSSH's client installed? Press Enter to go back."),
                      {core::kSshProgram}));
        wait_for_enter();
        return fill(std::string{tr("Could not start ssh to connect to {0}.")}, {host.destination});
    }
    if (ended.value() != 0) {
        // ssh's own message (no route, refused key, unknown command "housewerk" there) is on the screen above.
        out.line(fill(tr("The connection to {0} ended with exit code {1}. Press Enter to go back."),
                      {host.destination, std::to_string(ended.value())}));
        wait_for_enter();
        return fill(std::string{tr("The connection to {0} ended with exit code {1} (255: ssh could not connect; "
                                   "127: Housewerk is not installed there).")},
                    {host.destination, std::to_string(ended.value())});
    }
    return fill(std::string{tr("Back from {0}.")}, {host.destination});
}

/// Runs `sudo -- <this program> tui` in this terminal (bordwerk has given it back): sudo asks for the password on the
/// terminal, so it never passes through Housewerk. @return the line for the next TUI's log: how it ended.
[[nodiscard]] std::string run_tui_as_root(const takt::CommandOutput& out) {
    const Expected<std::string> sudo{platform::find_program(kSudoProgram)};
    const Expected<std::string> self{platform::self_executable()};
    if (!sudo.has_value() || !self.has_value()) {
        out.line(tr("sudo is not installed here: run `housewerk tui` as root another way. Press Enter to go back."));
        wait_for_enter();
        return std::string{tr("Could not open the terminal UI as root: sudo is not installed.")};
    }
    const std::array<const char*, 2U> words{"housewerk", "tui"};
    const std::vector<std::string> arguments{
        sudo_arguments(sudo.value(), self.value(), static_cast<int>(words.size()), words.data())};
    out.line(tr("Opening the terminal UI as root; quit it to come back here."));
    Expected<int> ended{Expected<int>::failure(takt::Status::kNotFound)};
    {
        // Ctrl+C at sudo's prompt is sudo's, as for `ssh -t`.
        const IgnoreInterrupts interrupts{};
        ended = platform::run_interactive(arguments);
    }
    if (!ended.has_value()) {
        out.line(fill(tr("{0} could not be started. Press Enter to go back."), {sudo.value()}));
        wait_for_enter();
        return fill(std::string{tr("Could not start {0}.")}, {sudo.value()});
    }
    if (ended.value() != 0) {
        // sudo's own message (a wrong password, an account that may not use sudo) is on the screen above.
        out.line(fill(tr("sudo ended with exit code {0}. Press Enter to go back."), {std::to_string(ended.value())}));
        wait_for_enter();
        return fill(std::string{tr("The terminal UI as root ended with exit code {0} (1: sudo refused, as for a wrong "
                                   "password or an account sudo does not allow).")},
                    {std::to_string(ended.value())});
    }
    return std::string{tr("Back from the terminal UI as root.")};
}

/// Runs Housewerk's editor on @p path in this terminal (bordwerk has given it back). @return the line for the next
/// TUI's log.
[[nodiscard]] std::string edit_in_terminal(const CliContext& context, const std::string& path,
                                           const takt::CommandOutput& out) {
    std::string outcome{};
    const takt::Status status{run_editor(path, false, context, outcome)};
    if (!takt::is_ok(status)) {
        out.line(fill(tr("The editor could not open it: {0}. Press Enter to go back."), {outcome}));
        wait_for_enter();
    }
    return outcome;
}

[[nodiscard]] takt::Status run_tui(CliContext& context, const std::string_view program_name,
                                   const takt::CommandArguments& arguments, const takt::CommandOutput& out) {
    if (!arguments.tokens().empty()) {
        context.error(std::string{tr("error: tui takes no options")});
        return takt::Status::kInvalidArgument;
    }
    if (!context.terminal.input || !context.terminal.output) {
        context.error(
            fill(std::string{tr("error: {0} tui needs a terminal on stdin and stdout; every command below works "
                                "without one:")},
                 {std::string{program_name}}));
        write_help(context, program_name, out);
        return takt::Status::kInvalidArgument;
    }

    TuiSetup setup{detect_tui_setup(context)};
    if (setup.root) {
        // bordwerk makes the folders it is given with mode 0700, parents included: made here first, /etc/housewerk and
        // /var/lib/housewerk stay readable for everyone (the system's policy is read by every account). bordwerk
        // reports itself what it then cannot write.
        for (const std::string& folder : {setup.bord_config_dir, setup.bord_state_dir}) {
            if (!folder.empty()) {
                static_cast<void>(core::ensure_folder(folder));
            }
        }
    }
    std::string back_note{};
    std::string edit{};  // kept between rounds: the TUI reopens in the edited file's folder
    takt::Status status{takt::Status::kOk};
    for (std::size_t round{0U}; round < kMaxConnections; ++round) {
        if (!setup.servers_file.empty()) {
            static_cast<void>(core::read_hosts(setup.servers_file, setup.recent));
        }
        core::RemoteHost host{};
        bool connect{false};
        bool sudo{false};
        status = run_deck_once(context, program_name, setup, back_note, out, host, connect, sudo, edit);
        if ((!connect && !sudo && edit.empty()) || !takt::is_ok(status)) {
            return status;
        }
        if (!edit.empty()) {
            back_note = edit_in_terminal(context, edit, out);
        } else {
            back_note = sudo ? run_tui_as_root(out) : hand_terminal_to(host, setup, out);
        }
        if (cancel_flag().load(std::memory_order_relaxed)) {
            // SIGTERM or SIGHUP while ssh ran: end as any command stopped that way.
            return takt::Status::kInterrupted;
        }
    }
    return status;
}

}  // namespace

takt::Status add_tui_command(CliContext& context, const std::string_view program_name) noexcept {
    // The registry keeps a view of the texts: tr()'s, which live as long as the program.
    return context.commands.add(
        "tui", tr("Opens the terminal UI: the cleaner, the explorer, memory, processes and a dashboard"), "",
        [&context, program_name](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_tui(context, program_name, arguments, out);
        });
}

}  // namespace house::cli
