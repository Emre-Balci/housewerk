/// @file tui_host.hpp
/// @brief What `housewerk tui` gives bordwerk: the commands (each one of the command line's), the metrics, the file
///        manager's actions and the milestones (docs/ARCHITECTURE.md, 8.1).

#ifndef HOUSE_CLI_TUI_HOST_HPP
#define HOUSE_CLI_TUI_HOST_HPP

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "bord/app/app.hpp"
#include "bord/host/command.hpp"
#include "bord/host/registry.hpp"
#include "cli/cli_context.hpp"
#include "cli/tui_run.hpp"
#include "platform/expected.hpp"
#include "platform/mounts.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// The most file systems shown as metrics (the dashboard has room for a few).
inline constexpr std::size_t kMaxSpaceMetrics{6U};
/// The most folders one file action empties at once.
inline constexpr std::size_t kMaxActionFolders{32U};

/// What the registry is built from: read once, before bordwerk starts (detect_tui_setup()), or given by a test.
struct TuiSetup final {
    platform::SystemRoots roots{};              ///< for /proc (memory metrics)
    std::vector<platform::Mount> file_systems;  ///< the local file systems shown as metrics (at most kMaxSpaceMetrics)
    std::string history_file;                   ///< empty: no "Freed by Housewerk" metric
    std::string account;                        ///< whose folders the file actions empty; empty: no file actions
    std::string home;                           ///< the folder `explore` starts in; empty: "/"
    std::string temp_parent{"/tmp"};            ///< where the file actions write their item file (a private folder)
    bool root{false};                           ///< running as root: bordwerk's file manager is read-only
    std::string bord_config_dir;  ///< as root: where bordwerk keeps its settings; empty: bordwerk's default
    std::string bord_state_dir;   ///< as root: where bordwerk keeps its badges; empty: bordwerk's default
    /// The list of recent servers, shared with the window (core/store/servers.hpp); empty as root, which neither
    /// reads nor writes a list.
    std::string servers_file;
    std::vector<core::RemoteHost> recent;  ///< read from servers_file each time the TUI opens
};

/// @return the program and arguments that open the TUI of @p host in this terminal: `ssh -t` with a connection time
///         limit and keep-alives, no forwardings, `--`, the destination, then the fixed words `[sudo] housewerk tui`.
///         Not BatchMode: there is a terminal, so ssh may ask for a password or to trust a new host key, and sudo for
///         its password. @p host must have no core::destination_problem().
[[nodiscard]] std::vector<std::string> remote_tui_arguments(const core::RemoteHost& host,
                                                            const std::string& ssh_program = core::kSshProgram);

/// Reads the setup of this machine and this run: the local file systems, and through a session (which reads and
/// changes nothing) the history file and the account this run works for. Errors leave the parts they concern empty.
[[nodiscard]] TuiSetup detect_tui_setup(const CliContext& context);

/// How bordwerk is started for @p setup. As root its file manager is read-only (bordwerk's copy, move, rename and
/// delete do not go through Housewerk's guards; browsing, preview and the folder actions, which do, stay), and its
/// settings and badges go to Housewerk's system folders instead of a home that sudo may have kept.
[[nodiscard]] bord::app::AppOptions tui_app_options(const TuiSetup& setup);

/// Opens @p app, which has not started, on the file manager in the folder of @p edited (the hub under it) instead of
/// the title screen: the TUI coming back from Housewerk's editor returns to where the file was chosen.
void open_at_edited_file(bord::app::App& app, const std::string& edited) noexcept;

/// Writes to @p log how this run is set up, as the person will want to know it when something is missing: running as
/// root (a read-only file manager, and whether bordwerk's settings are kept), the account the folder actions clean for,
/// the file systems on the dashboard, and whether the "Freed by Housewerk" metric is shown.
void log_tui_setup(const TuiSetup& setup, TuiLog& log);

/// Fills @p registry with Housewerk's commands, metrics, file actions and milestones. @p shared and @p setup must
/// outlive bordwerk's run (the functions keep pointers to them). @return kOk, or the registry's error (a bug).
[[nodiscard]] takt::Status build_tui_registry(TuiShared& shared, const TuiSetup& setup,
                                              bord::host::Registry& registry) noexcept;

/// The words of the command line for one bordwerk invocation: @p positional's value first (when not empty), then
/// "--name" for each set flag and "--name=value" for each other non-empty value. Two names are special: a choice
/// "selection" gives "--ticked" for "ticked" and "--group=<value>" otherwise; a choice "group" gives nothing for
/// "all". @p fixed is appended (e.g. "--yes").
[[nodiscard]] std::vector<std::string> cli_tokens(const std::vector<bord::host::ParamSpec>& params,
                                                  const bord::host::Invocation& invocation, std::string_view positional,
                                                  const std::vector<std::string>& fixed);

/// The custom items file that empties @p folders as @p account's personal items ("custom.tui.folder-<n>", action
/// delete-contents). @return kInvalidArgument (with @p problem) for a path that is not absolute and normalized, or
/// has a character the catalog would read as a wildcard or a variable (* ? [ ] { } $ ~ \), or too many folders.
[[nodiscard]] Expected<std::string> folder_items_json(const std::vector<std::string>& folders, std::string& problem);

}  // namespace house::cli

#endif  // HOUSE_CLI_TUI_HOST_HPP
