// What `housewerk tui` registers with bordwerk. Every command is one of the command line's, run by run_cli_command(),
// so the TUI keeps every rule the command line keeps: the engine decides what is safe, here only the words are chosen.

#include "cli/tui_host.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "bord/app/scenes.hpp"
#include "cli/engine_setup.hpp"
#include "cli/format.hpp"
#include "core/engine/session.hpp"
#include "core/json_text.hpp"
#include "core/model/item.hpp"
#include "core/store/atomic_file.hpp"
#include "core/store/history.hpp"
#include "core/text.hpp"
#include "features/explorer/explorer.hpp"
#include "features/finder/finder.hpp"
#include "features/fleet/fleet.hpp"
#include "features/log_growth/log_growth.hpp"
#include "features/network/network.hpp"
#include "features/network/network_format.hpp"
#include "features/network/network_watch.hpp"
#include "features/processes/end_process.hpp"
#include "features/processes/processes_watch.hpp"
#include "platform/environment.hpp"
#include "platform/net_files.hpp"
#include "platform/paths.hpp"
#include "platform/proc.hpp"
#include "platform/process_files.hpp"
#include "platform/sock_diag.hpp"
#include "platform/users.hpp"
#include "takt/containers/span.hpp"
#include "takt/time/clock.hpp"

namespace house::cli {

using bord::host::CommandSpec;
using bord::host::Invocation;
using bord::host::MetricKind;
using bord::host::MetricSample;
using bord::host::MetricSpec;
using bord::host::ParamKind;
using bord::host::ParamSpec;
using core::fill;
using core::tr;

namespace {

constexpr double kBytesPerGib{1024.0 * 1024.0 * 1024.0};
constexpr double kPercent{100.0};
constexpr double kHundredthsPerPercent{100.0};
constexpr std::uint32_t kSpacePeriodMs{5000U};
constexpr std::uint32_t kMemoryPeriodMs{2000U};
constexpr std::uint32_t kHistoryPeriodMs{10000U};
constexpr std::uint32_t kScanPeriodMs{1000U};
constexpr std::uint32_t kNetworkPeriodMs{1000U};
constexpr std::uint32_t kCpuPeriodMs{1000U};
constexpr std::uint32_t kConnectionsPeriodMs{2000U};
constexpr double kNanosPerSecond{1e9};
constexpr double kBytesPerKib{1024.0};
constexpr std::int64_t kMaxExploreDepth{64};
constexpr std::int64_t kDefaultExploreDepth{2};
constexpr std::int64_t kMaxFinderMiB{1048576};  ///< 1 TiB
constexpr std::int64_t kMaxFinderDays{36500};   ///< 100 years
constexpr std::int64_t kDefaultTop{10};
constexpr std::int64_t kMaxMemoryTop{200};
constexpr std::int64_t kMaxProcessSeconds{60};
constexpr std::int64_t kDefaultProcessSeconds{3};
constexpr std::int64_t kDefaultNetworkSeconds{2};
constexpr std::int64_t kMaxNetworkSeconds{60};
constexpr std::int64_t kDefaultWatchSeconds{1};
constexpr std::int64_t kDefaultWatchCount{300};
constexpr std::int64_t kMaxWatchCount{86400};
constexpr std::int64_t kDefaultProcessesTop{15};
constexpr std::int64_t kMaxProcessesTop{1000};
constexpr std::int64_t kDefaultSpacePercent{10};
constexpr std::int64_t kDefaultHistoryLast{20};
constexpr std::int64_t kMaxHistoryLast{100000};
/// Milestones of "Freed by Housewerk", in GiB.
constexpr double kFreedFirst{1.0};
constexpr double kFreedMore{10.0};
constexpr double kFreedLots{100.0};
constexpr std::string_view kFolderIdPrefix{"custom.tui.folder-"};
constexpr std::string_view kItemsFileName{"custom-items.json"};
constexpr std::string_view kBordFolder{
    "tui"};  ///< bordwerk's settings and badges as root, below Housewerk's system folders
/// The folder actions have no Cancel in bordwerk (FileActionFunction takes none).
const bord::host::CancelToken kNeverCancelled{};

/// The group choices of `plan` and `clean`: what may be cleaned, except packages, which the TUI leaves to the
/// command line, where they are named one by one (--item); "ticked" is what the user ticked.
[[nodiscard]] std::vector<std::string> clean_choices() {
    std::vector<std::string> choices{"ticked"};
    for (const core::Group group : core::kAllGroups) {
        if (core::group_is_cleanable(group) && (group != core::Group::kPackages)) {
            choices.emplace_back(core::group_name(group));
        }
    }
    return choices;
}

[[nodiscard]] std::vector<std::string> scan_choices() {
    std::vector<std::string> choices{"all"};
    for (const core::Group group : core::kAllGroups) {
        choices.emplace_back(core::group_name(group));
    }
    return choices;
}

[[nodiscard]] ParamSpec with_help(ParamSpec spec, std::string help) {
    spec.help = std::move(help);
    return spec;
}

/// How a bordwerk command maps to the command line's.
struct Mapping final {
    std::string command;             ///< the command line's command
    std::string positional;          ///< the parameter given first, without a name ("" for none)
    std::vector<std::string> fixed;  ///< words always appended
};

[[nodiscard]] takt::Status add_cli_command(TuiShared& shared, bord::host::Registry& registry, CommandSpec spec,
                                           Mapping mapping) {
    TuiShared* const state{&shared};
    const std::vector<ParamSpec> params{spec.params};
    const bool confirmed{spec.confirm};
    spec.run = [state, params, mapping = std::move(mapping), confirmed](const Invocation& invocation,
                                                                        bord::host::Output& out) noexcept {
        const std::vector<std::string> tokens{cli_tokens(params, invocation, mapping.positional, mapping.fixed)};
        return run_cli_command(*state, mapping.command, tokens, confirmed, invocation.cancel(), out);
    };
    return registry.add_command(std::move(spec));
}

[[nodiscard]] takt::Status add_cleaner_commands(TuiShared& shared, bord::host::Registry& registry) {
    const std::string group{std::string{tr("Clean")}};
    const ParamSpec mount{
        with_help(ParamSpec::path("mount", std::string{tr("File system")}),
                  std::string{tr("Only items on the file system holding this path; empty: every one")})};

    CommandSpec scan{};
    scan.name = "scan";
    scan.title = std::string{tr("Scan")};
    scan.summary = std::string{tr("Measures what the cleaner can remove, and changes nothing")};
    scan.group = group;
    scan.icon = U'⌕';
    scan.params.push_back(ParamSpec::choice("group", std::string{tr("Group")}, scan_choices(), "all"));
    scan.params.push_back(mount);
    takt::Status status{add_cli_command(shared, registry, std::move(scan), Mapping{"scan", {}, {}})};

    const ParamSpec selection{
        with_help(ParamSpec::choice("selection", std::string{tr("Items")}, clean_choices(), "safe"),
                  std::string{tr("A group, or what you ticked (packages: from the command line, by --item)")})};
    const ParamSpec trash{with_help(ParamSpec::flag("trash", std::string{tr("Move to the trash")}),
                                    std::string{tr("Space comes back only when the trash is emptied")})};
    if (takt::is_ok(status)) {
        CommandSpec plan{};
        plan.name = "plan";
        plan.title = std::string{tr("Plan")};
        plan.summary = std::string{tr("Shows what a clean would do, and changes nothing")};
        plan.group = group;
        plan.icon = U'☰';
        plan.params = {selection, mount, trash};
        status = add_cli_command(shared, registry, std::move(plan), Mapping{"plan", {}, {}});
    }
    if (takt::is_ok(status)) {
        CommandSpec clean{};
        clean.name = "clean";
        clean.title = std::string{tr("Clean")};
        clean.summary =
            std::string{tr("Cleans the chosen items: prints the plan, carries it out, prints what was freed")};
        clean.group = group;
        clean.icon = U'♻';
        clean.confirm = true;
        clean.params = {
            selection, mount,
            with_help(ParamSpec::flag("dry-run", std::string{tr("Dry run")}),
                      std::string{tr("Shows what would be done, changes nothing")}),
            trash,
            with_help(ParamSpec::flag("snapshot", std::string{tr("Snapshot first")}),
                      std::string{tr("With snapper or Timeshift, before a clean that touches the system")})};
        // bordwerk asked the person ("Run Clean?"): that is the --yes, as on a terminal (CliContext::person_confirmed).
        status = add_cli_command(shared, registry, std::move(clean), Mapping{"clean", {}, {"--yes"}});
    }
    return status;
}

/// "Servers at a glance": `fleet` over the servers typed (the recent ones by default) or a hosts file.
[[nodiscard]] takt::Status add_fleet_command(TuiShared& shared, const TuiSetup& setup, bord::host::Registry& registry) {
    std::string recent{};
    bool sudo{false};
    for (const core::RemoteHost& host : setup.recent) {
        recent += recent.empty() ? "" : ",";
        recent += host.destination;
        sudo = sudo || host.administrator;
    }
    CommandSpec fleet{};
    fleet.name = "fleet";
    fleet.title = std::string{tr("Servers at a glance")};
    fleet.summary = std::string{
        tr("What several servers could free, their fullest file system, restarts and reboots, over ssh (changes "
           "nothing)")};
    fleet.group = std::string{tr("System")};
    fleet.params.push_back(
        with_help(ParamSpec::text("servers", std::string{tr("Servers")}, recent),
                  std::string{tr("Separated by commas, as for ssh: host, user@host or an alias. Signs in with an ssh "
                                 "key or ssh-agent only")}));
    fleet.params.push_back(with_help(ParamSpec::path("hosts", std::string{tr("Hosts file")}, std::string{}),
                                     std::string{tr("One server per line; # starts a comment")}));
    fleet.params.push_back(with_help(ParamSpec::flag("sudo", std::string{tr("As root (sudo -n)")}, sudo),
                                     std::string{tr("sudo there must allow housewerk without a password")}));
    fleet.params.push_back(ParamSpec::integer("parallel", std::string{tr("At a time")},
                                              static_cast<std::int64_t>(fleet::kDefaultParallel), 1,
                                              static_cast<std::int64_t>(fleet::kMaxParallel)));
    return add_cli_command(shared, registry, std::move(fleet), Mapping{"fleet", {}, {}});
}

/// "Top processes" and "Watch processes": `processes`, once and live (`--watch`, a line per interval until Cancel).
[[nodiscard]] takt::Status add_processes_commands(TuiShared& shared, const std::string& group,
                                                  bord::host::Registry& registry) {
    const ParamSpec sort{
        with_help(ParamSpec::choice("sort", std::string{tr("Busiest by")}, {"cpu", "memory", "io"}, "cpu"),
                  std::string{tr("io: disk reads and writes (other users' only as root)")})};
    const ParamSpec top{
        ParamSpec::integer("top", std::string{tr("Processes")}, kDefaultProcessesTop, 1, kMaxProcessesTop)};
    CommandSpec once{};
    once.name = "processes";
    once.title = std::string{tr("Top processes")};
    once.summary = std::string{tr("The busiest processes, and the machine's CPU, memory and load, over a second")};
    once.group = group;
    once.params = {sort, top};
    takt::Status status{add_cli_command(shared, registry, std::move(once), Mapping{"processes", {}, {}})};
    if (takt::is_ok(status)) {
        CommandSpec watch{};
        watch.name = "processes-watch";
        watch.title = std::string{tr("Watch processes")};
        watch.summary = std::string{
            tr("Live: a line per interval with the CPU, memory, load and the busiest process, until Cancel")};
        watch.group = group;
        watch.icon = U'∿';
        watch.params = {
            with_help(ParamSpec::integer("seconds", std::string{tr("Every (seconds)")}, kDefaultWatchSeconds, 1,
                                         kMaxNetworkSeconds),
                      std::string{tr("The dashboard's CPU and Load tiles show the same live, with a graph")}),
            ParamSpec::integer("count", std::string{tr("Lines")}, kDefaultWatchCount, 1, kMaxWatchCount), sort};
        status = add_cli_command(shared, registry, std::move(watch), Mapping{"processes", {}, {"--watch"}});
    }
    return status;
}

/// The "Network" card: `network` with one section each (usage, ports, connections, who), so each form asks only
/// what its part needs.
[[nodiscard]] takt::Status add_network_commands(TuiShared& shared, bord::host::Registry& registry) {
    const std::string group{std::string{tr("Network")}};
    const ParamSpec top{ParamSpec::integer("top", std::string{tr("Rows per list")},
                                           static_cast<std::int64_t>(network::kDefaultTop), 1,
                                           static_cast<std::int64_t>(network::kMaxTop))};
    const ParamSpec seconds{with_help(ParamSpec::integer("seconds", std::string{tr("Seconds to measure")},
                                                         kDefaultNetworkSeconds, 0, kMaxNetworkSeconds),
                                      std::string{tr("The rates are measured over this time; 0: totals only")})};

    CommandSpec usage{};
    usage.name = "network-usage";
    usage.title = std::string{tr("Network usage")};
    usage.summary = std::string{tr("What each interface and each program sends and receives")};
    usage.group = group;
    usage.icon = U'⇅';
    usage.params = {seconds, top};
    takt::Status status{add_cli_command(shared, registry, std::move(usage), Mapping{"network", {}, {"--usage"}})};
    if (takt::is_ok(status)) {
        CommandSpec ports{};
        ports.name = "network-ports";
        ports.title = std::string{tr("Ports in use")};
        ports.summary = std::string{tr("Which ports are open, and which program and user waits on each")};
        ports.group = group;
        ports.params = {top};
        status = add_cli_command(shared, registry, std::move(ports), Mapping{"network", {}, {"--ports"}});
    }
    if (takt::is_ok(status)) {
        CommandSpec connections{};
        connections.name = "network-connections";
        connections.title = std::string{tr("Connections")};
        connections.summary = std::string{tr("Every connection: its two ends, its state, its program and its rate")};
        connections.group = group;
        connections.params = {seconds,
                              with_help(ParamSpec::flag("all", std::string{tr("Closing ones too")}),
                                        std::string{tr("Also the TCP connections that are closing (time-wait)")}),
                              top};
        status = add_cli_command(shared, registry, std::move(connections), Mapping{"network", {}, {"--connections"}});
    }
    if (takt::is_ok(status)) {
        CommandSpec watch{};
        watch.name = "network-watch";
        watch.title = std::string{tr("Watch the network")};
        watch.summary = std::string{
            tr("Live: a line per interval with what comes in and goes out, the connections and the busiest program, "
               "until Cancel")};
        watch.group = group;
        watch.icon = U'∿';
        watch.params = {
            with_help(ParamSpec::integer("seconds", std::string{tr("Every (seconds)")}, kDefaultWatchSeconds, 1,
                                         kMaxNetworkSeconds),
                      std::string{tr("The dashboard's Network in and out tiles show the same live, with a graph")}),
            ParamSpec::integer("count", std::string{tr("Lines")}, kDefaultWatchCount, 1, kMaxWatchCount)};
        status = add_cli_command(shared, registry, std::move(watch), Mapping{"network", {}, {"--watch"}});
    }
    if (takt::is_ok(status)) {
        CommandSpec close{};
        close.name = "network-close";
        close.title = std::string{tr("Close a connection")};
        close.summary = std::string{
            tr("Closes the TCP connection with these two ends (root): the program sees it reset and may connect "
               "again. Refused: ports, and the connection you work over")};
        close.group = group;
        close.icon = U'✕';
        close.confirm = true;  // bordwerk asks "Run Close a connection?": that is the --yes
        ParamSpec local{with_help(ParamSpec::text("local", std::string{tr("Local end")}),
                                  std::string{tr("As Connections shows it, such as 192.0.2.10:40000")})};
        local.required = true;
        ParamSpec remote{with_help(ParamSpec::text("remote", std::string{tr("Remote end")}),
                                   std::string{tr("As Connections shows it, such as 198.51.100.1:443")})};
        remote.required = true;
        close.params = {local, remote};
        status = add_cli_command(shared, registry, std::move(close), Mapping{"close-connection", {}, {"--yes"}});
    }
    if (takt::is_ok(status)) {
        CommandSpec who{};
        who.name = "network-who";
        who.title = std::string{tr("Who is connected")};
        who.summary = std::string{tr("Other machines connected to this one, and who is logged in")};
        who.group = group;
        who.params = {top};
        status = add_cli_command(shared, registry, std::move(who), Mapping{"network", {}, {"--who"}});
    }
    return status;
}

/// "Run as root (sudo)": records the wish for tui_command.cpp and ends the App, which then runs `sudo -- housewerk tui`
/// in this terminal (sudo asks for the password there) and opens this TUI again when that one is quit.
[[nodiscard]] takt::Status add_sudo_command(TuiShared& shared, bord::host::Registry& registry) {
    CommandSpec sudo{};
    sudo.name = "sudo";
    sudo.title = std::string{tr("Run as root (sudo)")};
    sudo.summary = std::string{
        tr("Opens this terminal UI as root, for what needs it (system items, every process); sudo asks for your "
           "password. Quit it to come back here")};
    sudo.group = std::string{tr("System")};
    sudo.icon = U'⚿';
    TuiShared* const state{&shared};
    sudo.run = [state](const Invocation& /*invocation*/, bord::host::Output& out) noexcept {
        out.line(tr("Opening the terminal UI as root: sudo asks for your password in the terminal."));
        {
            const std::scoped_lock lock{state->connect_mutex};
            state->sudo_requested = true;
        }
        bord::app::App* const app{state->app.load()};
        if (app != nullptr) {
            app->request_quit();
        }
        return takt::Status::kOk;
    };
    return registry.add_command(std::move(sudo));
}

/// "Connect to a server": checks the destination, records it for tui_command.cpp and ends the App, which then runs
/// `ssh -t <destination> [sudo] housewerk tui` in this terminal and opens this TUI again when it ends.
[[nodiscard]] takt::Status add_connect_command(TuiShared& shared, const TuiSetup& setup,
                                               bord::host::Registry& registry) {
    const bool any{!setup.recent.empty()};
    std::string recent{};
    for (const core::RemoteHost& host : setup.recent) {
        recent += recent.empty() ? "" : ", ";
        recent += host.administrator ? fill(tr("{0} (sudo)"), {host.destination}) : host.destination;
    }
    CommandSpec connect{};
    connect.name = "connect";
    connect.title = std::string{tr("Connect to a server")};
    connect.summary = std::string{tr("Opens the terminal UI of another machine over ssh; quit it to come back here")};
    connect.group = std::string{tr("System")};
    connect.params.push_back(with_help(
        ParamSpec::text("server", std::string{tr("Server")}, any ? setup.recent.front().destination : std::string{}),
        any ? fill(tr("As for ssh: host, user@host or an alias. Recent: {0}"), {recent})
            : std::string{tr("As for ssh: host, user@host or an alias of ~/.ssh/config")}));
    connect.params.push_back(
        with_help(ParamSpec::flag("sudo", std::string{tr("As root (sudo)")}, any && setup.recent.front().administrator),
                  std::string{tr("Runs Housewerk there through sudo, which may ask for your password")}));
    TuiShared* const state{&shared};
    connect.run = [state](const Invocation& invocation, bord::host::Output& out) noexcept {
        core::RemoteHost host{std::string{invocation.text("server")}, invocation.flag("sudo")};
        const std::string problem{core::destination_problem(host.destination)};
        if (!problem.empty()) {
            out.line(problem);
            return takt::Status::kInvalidArgument;
        }
        out.line(fill(tr("Opening the terminal UI of {0}: quit it there to come back here."), {host.destination}));
        {
            const std::scoped_lock lock{state->connect_mutex};
            state->connect_to = std::move(host);
            state->connect_requested = true;
        }
        bord::app::App* const app{state->app.load()};
        if (app != nullptr) {
            app->request_quit();
        }
        return takt::Status::kOk;
    };
    return registry.add_command(std::move(connect));
}

[[nodiscard]] takt::Status add_feature_commands(TuiShared& shared, const TuiSetup& setup,
                                                bord::host::Registry& registry) {
    const std::string start{setup.home.empty() ? std::string{"/"} : setup.home};
    const std::string explore_group{std::string{tr("Explore")}};
    const std::string system_group{std::string{tr("System")}};

    CommandSpec explore{};
    explore.name = "explore";
    explore.title = std::string{tr("Explore")};
    explore.summary = std::string{tr("Shows what fills a folder, biggest first")};
    explore.group = explore_group;
    explore.icon = U'▦';
    explore.params.push_back(ParamSpec::path("path", std::string{tr("Folder")}, start));
    explore.params.push_back(
        ParamSpec::integer("depth", std::string{tr("Depth")}, kDefaultExploreDepth, 0, kMaxExploreDepth));
    explore.params.push_back(ParamSpec::integer("top", std::string{tr("Rows per folder")}, kDefaultTop, 1,
                                                static_cast<std::int64_t>(explorer::kMaxTop)));
    explore.params.push_back(with_help(ParamSpec::flag("items", std::string{tr("Catalog items")}),
                                       std::string{tr("Name the cleaner's items that cover the folder or lie in it")}));
    takt::Status status{add_cli_command(shared, registry, std::move(explore), Mapping{"explore", "path", {}})};

    if (takt::is_ok(status)) {
        CommandSpec list_all{};
        list_all.name = "list-all";
        list_all.title = std::string{tr("List all")};
        list_all.summary = std::string{tr("Every file and folder with its category and kind, and the totals")};
        list_all.group = explore_group;
        list_all.params.push_back(ParamSpec::path("path", std::string{tr("Folder")}, start));
        list_all.params.push_back(with_help(ParamSpec::flag("totals-only", std::string{tr("Totals only")}, true),
                                            std::string{tr("Off: one line per file, which can be very long")}));
        status = add_cli_command(shared, registry, std::move(list_all), Mapping{"list-all", "path", {}});
    }
    if (takt::is_ok(status)) {
        CommandSpec find_files{};
        find_files.name = "find-files";
        find_files.title = std::string{tr("Find files")};
        find_files.summary = std::string{tr("Large, old and duplicate files in your folders; deletes nothing")};
        find_files.group = explore_group;
        find_files.params.push_back(with_help(ParamSpec::path("path", std::string{tr("Folder")}, std::string{}),
                                              std::string{tr("Empty: Downloads, Documents, Pictures, Videos, Music "
                                                             "and Desktop")}));
        find_files.params.push_back(ParamSpec::flag("large", std::string{tr("Large files")}));
        find_files.params.push_back(ParamSpec::flag("old", std::string{tr("Old files")}));
        find_files.params.push_back(ParamSpec::flag("duplicates", std::string{tr("Duplicates")}));
        find_files.params.push_back(with_help(ParamSpec::flag("hidden", std::string{tr("Hidden files")}),
                                              std::string{tr("Also look in hidden files and folders")}));
        find_files.params.push_back(ParamSpec::integer("large-mb", std::string{tr("Large from (MB)")},
                                                       static_cast<std::int64_t>(finder::kDefaultLargeMiB), 1,
                                                       kMaxFinderMiB));
        find_files.params.push_back(ParamSpec::integer("old-days", std::string{tr("Old after (days)")},
                                                       static_cast<std::int64_t>(finder::kDefaultOldDays), 1,
                                                       kMaxFinderDays));
        find_files.params.push_back(ParamSpec::integer("min-mb", std::string{tr("Smallest file (MB)")},
                                                       static_cast<std::int64_t>(finder::kDefaultMinMiB), 1,
                                                       kMaxFinderMiB));
        find_files.params.push_back(ParamSpec::integer("top", std::string{tr("Rows per list")},
                                                       static_cast<std::int64_t>(finder::kDefaultTop), 1,
                                                       static_cast<std::int64_t>(finder::kMaxTop)));
        status = add_cli_command(shared, registry, std::move(find_files), Mapping{"find-files", "path", {}});
    }
    if (takt::is_ok(status)) {
        CommandSpec memory{};
        memory.name = "memory";
        memory.title = std::string{tr("Memory")};
        memory.summary = std::string{tr("How memory is used: available, cache, swap, pressure, the biggest processes")};
        memory.group = system_group;
        memory.params.push_back(ParamSpec::integer("top", std::string{tr("Processes")}, kDefaultTop, 1, kMaxMemoryTop));
        status = add_cli_command(shared, registry, std::move(memory), Mapping{"memory", {}, {}});
    }
    if (takt::is_ok(status)) {
        CommandSpec free_memory{};
        free_memory.name = "free-memory";
        free_memory.title = std::string{tr("Free memory")};
        free_memory.summary =
            std::string{tr("Gives memory back (none ticked: what is safe here); caches refill as programs run")};
        free_memory.group = system_group;
        free_memory.confirm = true;
        free_memory.params.push_back(ParamSpec::flag("reclaim", std::string{tr("Reclaim idle memory")}));
        free_memory.params.push_back(ParamSpec::flag("drop-caches", std::string{tr("Drop caches (root)")}));
        free_memory.params.push_back(ParamSpec::flag("slab", std::string{tr("Drop slab caches (root)")}));
        free_memory.params.push_back(ParamSpec::flag("compact", std::string{tr("Compact memory (root)")}));
        status = add_cli_command(shared, registry, std::move(free_memory), Mapping{"free-memory", {}, {}});
    }
    if (takt::is_ok(status)) {
        CommandSpec processes{};
        processes.name = "check-processes";
        processes.title = std::string{tr("Check processes")};
        processes.summary =
            std::string{tr("Processes worth a look: heavy use, stuck, leftover, hiding (changes nothing)")};
        processes.group = system_group;
        processes.params.push_back(ParamSpec::integer("seconds", std::string{tr("Seconds to watch")},
                                                      kDefaultProcessSeconds, 1, kMaxProcessSeconds));
        status = add_cli_command(shared, registry, std::move(processes), Mapping{"check-processes", {}, {}});
    }
    if (takt::is_ok(status)) {
        CommandSpec send{};
        send.name = "send-signal";
        send.title = std::string{tr("Send a signal")};
        send.summary = std::string{
            tr("Sends the signal you choose to a process: end, kill, pause, resume... Refuses the system's and your "
               "session's own")};
        send.group = system_group;
        send.icon = U'⚡';
        send.confirm = true;  // bordwerk asks "Run Send a signal?": that is the --yes
        ParamSpec pid{with_help(ParamSpec::text("pid", std::string{tr("Process (pid)")}),
                                std::string{tr("Its number, as Check processes or Memory shows it")})};
        pid.required = true;
        std::vector<std::string> names{};
        for (const processes::SignalInfo& info : processes::signal_infos()) {
            names.emplace_back(info.name);
        }
        send.params = {
            pid,
            with_help(ParamSpec::choice("signal", std::string{tr("Signal")}, names, "term"),
                      std::string{tr("term asks it to end; kill ends it at once; stop pauses and cont resumes; hup "
                                     "reloads many daemons; int is Ctrl+C; quit may dump core; usr1/usr2: the "
                                     "program decides")})};
        status = add_cli_command(shared, registry, std::move(send), Mapping{"send-signal", "pid", {"--yes"}});
    }
    if (takt::is_ok(status)) {
        status = add_processes_commands(shared, system_group, registry);
    }
    if (takt::is_ok(status)) {
        status = add_network_commands(shared, registry);
    }
    if (takt::is_ok(status)) {
        CommandSpec restarts{};
        restarts.name = "check-restart";
        restarts.title = std::string{tr("Check restarts")};
        restarts.summary =
            std::string{tr("Services and programs running code an upgrade replaced, and whether to reboot")};
        restarts.group = system_group;
        status = add_cli_command(shared, registry, std::move(restarts), Mapping{"check-restart", {}, {}});
    }
    if (takt::is_ok(status)) {
        CommandSpec logs{};
        logs.name = "log-growth";
        logs.title = std::string{tr("Log growth")};
        logs.summary = std::string{
            tr("Which logs and journals grow fastest, and the journald and logrotate limits to set (changes nothing)")};
        logs.group = system_group;
        logs.params.push_back(ParamSpec::integer("top", std::string{tr("Logs listed")},
                                                 static_cast<std::int64_t>(loggrowth::kDefaultTop), 1,
                                                 static_cast<std::int64_t>(loggrowth::kMaxTop)));
        status = add_cli_command(shared, registry, std::move(logs), Mapping{"log-growth", {}, {}});
    }
    if (takt::is_ok(status)) {
        CommandSpec space{};
        space.name = "check-space";
        space.title = std::string{tr("Check space")};
        space.summary = std::string{tr("Whether a file system has enough free space")};
        space.group = system_group;
        space.params.push_back(ParamSpec::path("mount", std::string{tr("File system")}, "/"));
        space.params.push_back(
            ParamSpec::integer("threshold-percent", std::string{tr("Low below (%)")}, kDefaultSpacePercent, 1, 99));
        // No desktop notification or hook from here: the answer is on the screen.
        status = add_cli_command(shared, registry, std::move(space), Mapping{"check-space", {}, {"--notify=none"}});
    }
    if (takt::is_ok(status) && !setup.root) {
        status = add_sudo_command(shared, registry);
    }
    if (takt::is_ok(status)) {
        status = add_connect_command(shared, setup, registry);
    }
    if (takt::is_ok(status)) {
        status = add_fleet_command(shared, setup, registry);
    }
    if (takt::is_ok(status)) {
        CommandSpec history{};
        history.name = "history";
        history.title = std::string{tr("History")};
        history.summary = std::string{tr("What past cleans freed, newest first")};
        history.group = std::string{tr("Records")};
        history.params.push_back(
            ParamSpec::integer("last", std::string{tr("Cleans")}, kDefaultHistoryLast, 1, kMaxHistoryLast));
        status = add_cli_command(shared, registry, std::move(history), Mapping{"history", {}, {}});
    }
    return status;
}

/// The bytes of every interface but the loopback at the last sample of a network tile (each tile has its own).
struct NetworkRate final {
    std::mutex mutex;
    bool has_previous{false};
    std::uint64_t bytes{0U};
    std::int64_t taken_ns{0};
};

/// The rate of one direction of the network since the tile's last sample (/proc/net/dev), in KiB/s.
[[nodiscard]] takt::Status sample_network(const platform::SystemRoots& roots, const bool received, NetworkRate& rate,
                                          MetricSample& sample) {
    const Expected<std::vector<platform::InterfaceCounters>> interfaces{platform::read_net_dev(roots)};
    if (!interfaces.has_value()) {
        return takt::Status::kNotFound;
    }
    std::uint64_t bytes{0U};
    for (const platform::InterfaceCounters& counters : interfaces.value()) {
        if (!network::is_loopback_interface(counters.name)) {
            bytes += received ? counters.received_bytes : counters.sent_bytes;
        }
    }
    const std::int64_t now{takt::MonotonicClock::now().time_since_epoch().count()};
    const std::scoped_lock lock{rate.mutex};
    if (rate.has_previous && (now > rate.taken_ns) && (bytes >= rate.bytes)) {
        const double seconds{static_cast<double>(now - rate.taken_ns) / kNanosPerSecond};
        const double per_second{static_cast<double>(bytes - rate.bytes) / seconds};
        sample.value = per_second / kBytesPerKib;
        sample.text = network::rate_text(static_cast<std::uint64_t>(per_second));
    } else {
        sample.text = std::string{tr("measuring...")};
    }
    rate.has_previous = true;
    rate.bytes = bytes;
    rate.taken_ns = now;
    return takt::Status::kOk;
}

/// The machine's CPU time at the CPU tile's last sample.
struct CpuUse final {
    std::mutex mutex;
    bool has_previous{false};
    platform::CpuTimes times{};
};

/// The machine's CPU in use since the tile's last sample (/proc/stat), in percent.
[[nodiscard]] takt::Status sample_cpu(const platform::SystemRoots& roots, CpuUse& use, MetricSample& sample) {
    const Expected<platform::CpuTimes> times{platform::read_cpu_times(roots)};
    if (!times.has_value()) {
        return takt::Status::kNotFound;
    }
    const platform::CpuTimes& now{times.value()};
    const std::scoped_lock lock{use.mutex};
    if (use.has_previous && (now.total > use.times.total)) {
        const std::uint64_t total{now.total - use.times.total};
        const std::uint64_t idle{(now.idle >= use.times.idle) ? (now.idle - use.times.idle) : 0U};
        sample.value =
            (idle >= total) ? 0.0 : ((static_cast<double>(total - idle) * kPercent) / static_cast<double>(total));
        sample.text = fill(std::string{tr("{0}% of {1} cores")},
                           {std::to_string(std::lround(sample.value)), std::to_string(now.cores)});
    } else {
        sample.text = std::string{tr("measuring...")};
    }
    use.has_previous = true;
    use.times = now;
    return takt::Status::kOk;
}

/// The load average over a minute (/proc/loadavg).
[[nodiscard]] takt::Status sample_load(const platform::SystemRoots& roots, MetricSample& sample) {
    const processes::LoadAverage load{processes::read_loadavg(roots)};
    if (!load.known) {
        return takt::Status::kNotFound;
    }
    sample.value = load.one;
    return takt::Status::kOk;
}

/// TCP connections to and from other machines now (sock_diag).
[[nodiscard]] takt::Status sample_connections(MetricSample& sample) {
    const Expected<std::vector<platform::InetSocket>> sockets{
        platform::read_inet_sockets(platform::SocketProtocol::kTcp)};
    if (!sockets.has_value()) {
        sample.text = std::string{tr("not available")};
        return takt::Status::kOk;
    }
    std::size_t count{0U};
    for (const platform::InetSocket& socket : sockets.value()) {
        if ((socket.state == static_cast<std::uint8_t>(platform::SocketState::kEstablished)) &&
            !network::is_loopback(socket.remote_address, socket.ipv6)) {
            ++count;
        }
    }
    sample.value = static_cast<double>(count);
    return takt::Status::kOk;
}

/// The share of a file system in use, for the dashboard.
[[nodiscard]] takt::Status sample_space(const std::string& mount_point, MetricSample& sample) {
    const takt::Result<platform::Space> space{platform::space_of(mount_point)};
    if (!space.has_value() || (space.value().total == 0U)) {
        return takt::Status::kNotFound;
    }
    const platform::Space& value{space.value()};
    const std::uint64_t used{value.total - value.free};
    sample.value = (static_cast<double>(used) * kPercent) / static_cast<double>(value.total);
    sample.text = fill(std::string{tr("{0}% used, {1} free")},
                       {std::to_string(std::lround(sample.value)), format_bytes(value.available)});
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status sample_reclaimable(const TuiShared& shared, MetricSample& sample) {
    if (!shared.has_scan.load(std::memory_order_acquire)) {
        sample.text = std::string{tr("run Scan to measure")};
        return takt::Status::kOk;
    }
    const std::uint64_t bytes{shared.scan_bytes.load(std::memory_order_relaxed)};
    sample.value = static_cast<double>(bytes) / kBytesPerGib;
    sample.text = fill(std::string{tr("{0} in {1} items (an estimate: caches refill)")},
                       {format_bytes(bytes), std::to_string(shared.scan_items.load(std::memory_order_relaxed))});
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status sample_available(const platform::SystemRoots& roots, MetricSample& sample) {
    const takt::Result<platform::MemInfo> info{platform::read_meminfo(roots)};
    if (!info.has_value() || (info.value().total == 0U)) {
        return takt::Status::kNotFound;
    }
    const platform::MemInfo& value{info.value()};
    const std::uint64_t free{value.has_available ? value.available : (value.free + value.buffers + value.cached)};
    sample.value = (static_cast<double>(free) * kPercent) / static_cast<double>(value.total);
    sample.text = fill(std::string{tr("{0} of {1}")}, {format_bytes(free), format_bytes(value.total)});
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status sample_pressure(const platform::SystemRoots& roots, MetricSample& sample) {
    const takt::Result<platform::Pressure> read{platform::read_pressure(roots, "memory")};
    if (read.has_value()) {
        sample.value = static_cast<double>(read.value().some_avg10) / kHundredthsPerPercent;
    } else {
        sample.text = std::string{tr("not reported by this kernel")};
    }
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status sample_freed(const std::string& file, MetricSample& sample) {
    const core::History history{file};
    const Expected<std::vector<core::HistoryEntry>> entries{history.read(nullptr)};
    if (!entries.has_value()) {
        return takt::Status::kNotFound;
    }
    std::uint64_t bytes{0U};
    std::size_t cleans{0U};
    for (const core::HistoryEntry& entry : entries.value()) {
        if (!entry.dry_run) {
            bytes += entry.freed_bytes;
            ++cleans;
        }
    }
    sample.value = static_cast<double>(bytes) / kBytesPerGib;
    sample.text = fill(std::string{tr("{0} in {1} cleans")}, {format_bytes(bytes), std::to_string(cleans)});
    return takt::Status::kOk;
}

/// A metric's name, title, unit, kind and period; the rest as MetricSpec's defaults.
[[nodiscard]] MetricSpec metric(std::string name, std::string title, std::string unit, const MetricKind kind,
                                const std::uint32_t period_ms) {
    MetricSpec spec{};
    spec.name = std::move(name);
    spec.title = std::move(title);
    spec.unit = std::move(unit);
    spec.kind = kind;
    spec.period_ms = period_ms;
    return spec;
}

/// A gauge from 0 to 100 percent that turns warn and bad at the thresholds.
[[nodiscard]] MetricSpec percent_gauge(std::string name, std::string title, const std::uint32_t period_ms,
                                       const double warn_at, const double bad_at, const bool lower_is_worse) {
    MetricSpec spec{metric(std::move(name), std::move(title), "%", MetricKind::kGauge, period_ms)};
    spec.min = 0.0;
    spec.max = kPercent;
    spec.warn_at = warn_at;
    spec.bad_at = bad_at;
    spec.lower_is_worse = lower_is_worse;
    return spec;
}

[[nodiscard]] takt::Status add_space_metrics(const TuiSetup& setup, bord::host::Registry& registry) {
    takt::Status status{takt::Status::kOk};
    const std::size_t count{std::min(setup.file_systems.size(), kMaxSpaceMetrics)};
    for (std::size_t index{0U}; takt::is_ok(status) && (index < count); ++index) {
        const std::string point{setup.file_systems[index].mount_point};
        MetricSpec space{percent_gauge("space:" + point, fill(std::string{tr("Used on {0}")}, {point}), kSpacePeriodMs,
                                       85.0, 95.0, false)};
        space.sample = [point](MetricSample& sample) noexcept { return sample_space(point, sample); };
        status = registry.add_metric(std::move(space));
    }
    return status;
}

/// Live network tiles: what comes in and goes out (with their sparklines), and the connections to other machines.
[[nodiscard]] takt::Status add_network_metrics(const TuiSetup& setup, bord::host::Registry& registry) {
    const platform::SystemRoots* const roots{&setup.roots};
    takt::Status status{takt::Status::kOk};
    for (const bool received : {true, false}) {
        MetricSpec spec{metric(received ? "network.in" : "network.out",
                               std::string{received ? tr("Network in") : tr("Network out")}, "KiB/s",
                               MetricKind::kValue, kNetworkPeriodMs)};
        const std::shared_ptr<NetworkRate> rate{std::make_shared<NetworkRate>()};
        spec.sample = [roots, received, rate](MetricSample& sample) noexcept {
            return sample_network(*roots, received, *rate, sample);
        };
        if (takt::is_ok(status)) {
            status = registry.add_metric(std::move(spec));
        }
    }
    if (takt::is_ok(status)) {
        MetricSpec connections{metric("network.connections", std::string{tr("Connections")}, "", MetricKind::kValue,
                                      kConnectionsPeriodMs)};
        connections.sample = [](MetricSample& sample) noexcept { return sample_connections(sample); };
        status = registry.add_metric(std::move(connections));
    }
    return status;
}

[[nodiscard]] takt::Status add_metrics(const TuiShared& shared, const TuiSetup& setup, bord::host::Registry& registry) {
    takt::Status status{add_space_metrics(setup, registry)};
    const TuiShared* const state{&shared};
    const platform::SystemRoots* const roots{&setup.roots};
    if (takt::is_ok(status)) {
        MetricSpec reclaimable{metric("housewerk.reclaimable", std::string{tr("Reclaimable (last scan)")}, "GiB",
                                      MetricKind::kValue, kScanPeriodMs)};
        reclaimable.sample = [state](MetricSample& sample) noexcept { return sample_reclaimable(*state, sample); };
        status = registry.add_metric(std::move(reclaimable));
    }
    if (takt::is_ok(status)) {
        MetricSpec available{
            percent_gauge("memory.available", std::string{tr("Memory available")}, kMemoryPeriodMs, 15.0, 5.0, true)};
        available.sample = [roots](MetricSample& sample) noexcept { return sample_available(*roots, sample); };
        status = registry.add_metric(std::move(available));
    }
    if (takt::is_ok(status)) {
        MetricSpec pressure{percent_gauge("memory.pressure", std::string{tr("Memory pressure (10 s)")}, kMemoryPeriodMs,
                                          5.0, 20.0, false)};
        pressure.sample = [roots](MetricSample& sample) noexcept { return sample_pressure(*roots, sample); };
        status = registry.add_metric(std::move(pressure));
    }
    if (takt::is_ok(status)) {
        MetricSpec cpu{percent_gauge("cpu.used", std::string{tr("CPU")}, kCpuPeriodMs, 80.0, 95.0, false)};
        const std::shared_ptr<CpuUse> use{std::make_shared<CpuUse>()};
        cpu.sample = [roots, use](MetricSample& sample) noexcept { return sample_cpu(*roots, *use, sample); };
        status = registry.add_metric(std::move(cpu));
    }
    if (takt::is_ok(status)) {
        MetricSpec load{metric("cpu.load", std::string{tr("Load (1 min)")}, "", MetricKind::kValue, kCpuPeriodMs)};
        load.sample = [roots](MetricSample& sample) noexcept { return sample_load(*roots, sample); };
        status = registry.add_metric(std::move(load));
    }
    if (takt::is_ok(status)) {
        status = add_network_metrics(setup, registry);
    }
    if (takt::is_ok(status) && !setup.history_file.empty()) {
        MetricSpec freed{metric("housewerk.freed", std::string{tr("Freed by Housewerk")}, "GiB", MetricKind::kValue,
                                kHistoryPeriodMs)};
        const std::string file{setup.history_file};
        freed.sample = [file](MetricSample& sample) noexcept { return sample_freed(file, sample); };
        status = registry.add_metric(std::move(freed));
    }
    return status;
}

/// Empties @p paths through `clean`, as personal custom items of the setup's account.
[[nodiscard]] takt::Status empty_folders(TuiShared& shared, const TuiSetup& setup,
                                         const takt::Span<const std::string> paths, const bool trash,
                                         bord::host::Output& out) {
    if (setup.account.empty()) {
        out.line(std::string{
            tr("Housewerk works for no account in this run, so it cannot empty a folder for anyone: use a custom item "
               "and --user on the command line.")});
        shared.log.warn(tr("A folder action was refused: Housewerk works for no account in this run."));
        return takt::Status::kNotSupported;
    }
    const std::vector<std::string> folders{paths.begin(), paths.end()};
    std::string listed{};
    for (const std::string& path : folders) {
        listed += listed.empty() ? path : (", " + path);
    }
    shared.log.info(
        fill(trash ? tr("Emptying into the trash, as {0}'s items: {1}") : tr("Emptying for good, as {0}'s items: {1}"),
             {setup.account, listed}));
    std::string problem{};
    const Expected<std::string> json{folder_items_json(folders, problem)};
    if (!json.has_value()) {
        out.line(fill(std::string{tr("error: {0}")}, {problem}));
        return json.status();
    }
    std::string folder{platform::join_path(setup.temp_parent, "housewerk-tui-XXXXXX")};
    if (::mkdtemp(folder.data()) == nullptr) {
        out.line(fill(std::string{tr("error: no private folder could be made in {0}")}, {setup.temp_parent}));
        return takt::Status::kSystemError;
    }
    const std::string file{platform::join_path(folder, kItemsFileName)};
    takt::Status status{core::write_file_atomically(file, json.value(), S_IRUSR | S_IWUSR)};
    if (takt::is_ok(status)) {
        std::vector<std::string> tokens{"--custom-items=" + file, "--user=" + setup.account};
        for (std::size_t index{0U}; index < folders.size(); ++index) {
            tokens.push_back("--item=" + std::string{kFolderIdPrefix} + std::to_string(index + 1U) + "@" +
                             setup.account);
        }
        tokens.emplace_back("--yes");
        if (trash) {
            tokens.emplace_back("--trash");
        }
        out.line(
            std::string{tr("Each folder is checked like any item: protected paths, folders too broad to empty and your "
                           "exclusions are refused, with a note.")});
        status = run_cli_command(shared, "clean", tokens, true, kNeverCancelled, out);
    } else {
        out.line(fill(std::string{tr("error: {0} could not be written")}, {file}));
    }
    static_cast<void>(::unlink(file.c_str()));
    static_cast<void>(::rmdir(folder.c_str()));
    return status;
}

[[nodiscard]] takt::Status add_file_actions(TuiShared& shared, const TuiSetup& setup, bord::host::Registry& registry) {
    TuiShared* const state{&shared};
    const TuiSetup* const where{&setup};
    takt::Status status{takt::Status::kOk};
    for (const bool trash : {true, false}) {
        if (!takt::is_ok(status)) {
            break;
        }
        bord::host::FileActionSpec action{};
        action.name = trash ? "housewerk.empty-to-trash" : "housewerk.empty";
        action.title = trash ? std::string{tr("Empty this folder into the trash (Housewerk)")}
                             : std::string{tr("Empty this folder for good (Housewerk)")};
        action.applies = bord::host::Applies::kDirectories;
        action.multiple = true;
        action.confirm = true;
        action.run = [state, where, trash](const takt::Span<const std::string> paths,
                                           bord::host::Output& out) noexcept {
            return empty_folders(*state, *where, paths, trash, out);
        };
        status = registry.add_file_action(std::move(action));
    }
    if (takt::is_ok(status)) {
        // Housewerk's own editor, in this terminal: the TUI ends, the editor runs, the TUI comes back
        // (tui_command.cpp). Enter on a file runs it as well as the action menu ('a'). As root too: the editor asks
        // once more before saving a file root owns.
        bord::host::FileActionSpec edit{};
        edit.name = "housewerk.edit";
        edit.title = std::string{tr("Edit (Housewerk)")};
        edit.applies = bord::host::Applies::kFiles;
        edit.multiple = false;
        edit.confirm = false;
        edit.opens = true;  // Enter on a file opens it in the editor (bordwerk D-17); it stays in the action menu too
        edit.run = [state](const takt::Span<const std::string> paths, bord::host::Output& out) noexcept {
            if (paths.size() != 1U) {
                out.line(tr("Choose one file to edit."));
                return takt::Status::kInvalidArgument;
            }
            out.line(fill(tr("Opening {0} in Housewerk's editor: ^S saves, ^Q comes back here."), {paths[0]}));
            {
                const std::scoped_lock lock{state->connect_mutex};
                state->edit_requested = true;
                state->edit_path = paths[0];
            }
            bord::app::App* const app{state->app.load()};
            if (app != nullptr) {
                app->request_quit();
            }
            return takt::Status::kOk;
        };
        status = registry.add_file_action(std::move(edit));
    }
    return status;
}

[[nodiscard]] takt::Status add_milestones(const TuiSetup& setup, bord::host::Registry& registry) {
    using Kind = bord::host::MilestoneSpec::Kind;
    struct Row final {
        const char* name;
        std::string title;
        std::string description;
        char32_t badge;
        Kind kind;
        const char* target;
        double threshold;
    };
    std::vector<Row> rows{
        {"first-scan", std::string{tr("Looked around")}, std::string{tr("Run a scan")}, U'⌕', Kind::kCommandRuns,
         "scan", 1.0},
        {"first-plan", std::string{tr("Look before you leap")}, std::string{tr("Make a plan before cleaning")}, U'☰',
         Kind::kCommandRuns, "plan", 1.0},
        {"first-clean", std::string{tr("First sweep")}, std::string{tr("Finish a clean")}, U'♻', Kind::kCommandRuns,
         "clean", 1.0},
        {"explorer", std::string{tr("Cartographer")}, std::string{tr("Explore folders ten times")}, U'▦',
         Kind::kCommandRuns, "explore", 10.0},
    };
    if (!setup.history_file.empty()) {
        rows.push_back({"freed-1", std::string{tr("A gigabyte back")}, std::string{tr("Free 1 GiB with Housewerk")},
                        U'★', Kind::kMetricAtLeast, "housewerk.freed", kFreedFirst});
        rows.push_back({"freed-10", std::string{tr("Spring cleaning")}, std::string{tr("Free 10 GiB with Housewerk")},
                        U'✦', Kind::kMetricAtLeast, "housewerk.freed", kFreedMore});
        rows.push_back({"freed-100", std::string{tr("Clean sweep")}, std::string{tr("Free 100 GiB with Housewerk")},
                        U'✪', Kind::kMetricAtLeast, "housewerk.freed", kFreedLots});
    }
    takt::Status status{takt::Status::kOk};
    for (Row& row : rows) {
        if (!takt::is_ok(status)) {
            break;
        }
        bord::host::MilestoneSpec milestone{};
        milestone.name = row.name;
        milestone.title = std::move(row.title);
        milestone.description = std::move(row.description);
        milestone.badge = row.badge;
        milestone.kind = row.kind;
        milestone.target = row.target;
        milestone.threshold = row.threshold;
        status = registry.add_milestone(std::move(milestone));
    }
    return status;
}

/// Characters the catalog reads in a path as a wildcard, a variable, the home or an escape.
[[nodiscard]] bool has_special_character(const std::string_view path) noexcept {
    return path.find_first_of("*?[]{}$~\\\n") != std::string_view::npos;
}

}  // namespace

std::vector<std::string> cli_tokens(const std::vector<ParamSpec>& params, const Invocation& invocation,
                                    const std::string_view positional, const std::vector<std::string>& fixed) {
    std::vector<std::string> tokens{};
    if (!positional.empty()) {
        const std::string_view value{invocation.text(positional)};
        if (!value.empty()) {
            tokens.emplace_back(value);
        }
    }
    for (const ParamSpec& param : params) {
        const std::string_view value{invocation.text(param.name)};
        if (param.name == positional) {
            continue;
        }
        if (param.kind == ParamKind::kFlag) {
            if (invocation.flag(param.name)) {
                tokens.push_back("--" + param.name);
            }
        } else if (value.empty()) {
            // Not given: the command's own default.
        } else if ((param.kind == ParamKind::kChoice) && (param.name == "selection")) {
            tokens.push_back((value == "ticked") ? std::string{"--ticked"} : "--group=" + std::string{value});
        } else if ((param.kind == ParamKind::kChoice) && (param.name == "group") && (value == "all")) {
            // Every group: scan's default.
        } else {
            tokens.push_back("--" + param.name + "=" + std::string{value});
        }
    }
    tokens.insert(tokens.end(), fixed.begin(), fixed.end());
    return tokens;
}

Expected<std::string> folder_items_json(const std::vector<std::string>& folders, std::string& problem) {
    if (folders.empty() || (folders.size() > kMaxActionFolders)) {
        problem = fill(std::string{tr("choose from 1 to {0} folders")}, {std::to_string(kMaxActionFolders)});
        return Expected<std::string>::failure(takt::Status::kInvalidArgument);
    }
    for (const std::string& folder : folders) {
        const Expected<std::string> normalized{platform::normalize_path(folder)};
        if (!normalized.has_value() || (normalized.value() != folder) || (folder == "/")) {
            problem = fill(std::string{tr("\"{0}\" is not an absolute, normalized path of a folder")}, {folder});
            return Expected<std::string>::failure(takt::Status::kInvalidArgument);
        }
        if (has_special_character(folder)) {
            problem =
                fill(std::string{tr(
                         "\"{0}\" has a character Housewerk would read as a wildcard, a variable or the home: empty "
                         "it from the file manager instead")},
                     {folder});
            return Expected<std::string>::failure(takt::Status::kInvalidArgument);
        }
    }
    std::string text{core::write_json(2U, [&folders](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("items");
        writer.begin_array();
        for (std::size_t index{0U}; index < folders.size(); ++index) {
            writer.begin_object();
            writer.key("id");
            writer.string(std::string{kFolderIdPrefix} + std::to_string(index + 1U));
            writer.key("name");
            writer.string(folders[index]);
            writer.key("description");
            writer.string("Emptied from housewerk tui");
            writer.key("group");
            writer.string("personal");
            writer.key("action");
            writer.string("delete-contents");
            writer.key("paths");
            writer.begin_array();
            writer.string(folders[index]);
            writer.end_array();
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    })};
    if (text.empty()) {
        problem = std::string{std::string{tr("the item file could not be written")}};
        return Expected<std::string>::failure(takt::Status::kResourceLimit);
    }
    return Expected<std::string>::success(std::move(text));
}

std::vector<std::string> remote_tui_arguments(const core::RemoteHost& host, const std::string& ssh_program) {
    // `--` ends ssh's options, so the destination is never read as one (destination_problem refuses a dash too). The
    // remote command is fixed words: nothing typed into the form but the destination reaches ssh.
    std::vector<std::string> arguments{ssh_program, "-t",
                                       "-o",        "ConnectTimeout=20",
                                       "-o",        "ServerAliveInterval=15",
                                       "-o",        "ServerAliveCountMax=4",
                                       "-o",        "ClearAllForwardings=yes",
                                       "--",        host.destination};
    if (host.administrator) {
        arguments.emplace_back("sudo");
    }
    arguments.emplace_back("housewerk");
    arguments.emplace_back("tui");
    return arguments;
}

TuiSetup detect_tui_setup(const CliContext& context) {
    TuiSetup setup{};
    const Expected<std::vector<platform::Mount>> mounts{platform::read_mounts(setup.roots)};
    if (mounts.has_value()) {
        for (const platform::Mount& mount : platform::local_file_systems(mounts.value())) {
            if (mount.kind == platform::FsKind::kLocal) {
                setup.file_systems.push_back(mount);
            }
        }
    }
    const platform::Variables variables{platform::process_variables()};
    const auto tmp{variables.find("TMPDIR")};
    if ((tmp != variables.end()) && !tmp->second.empty() && (tmp->second.front() == '/')) {
        setup.temp_parent = tmp->second;
    }
    // A session only to learn where the history is and whom this run works for: it reads, and writes nothing. Its
    // notes (an invalid custom item, say) are for the commands to show, not here.
    setup.root = platform::current_identity().is_root();
    const CliContext quiet{context.commands, context.light};
    const std::unique_ptr<core::Session> session{open_session(core::SessionOptions{}, quiet)};
    if (session != nullptr) {
        setup.history_file = session->locations().history_file;
        if (!setup.root) {
            setup.servers_file = platform::join_path(session->locations().config_dir, core::kServersFileName);
        }
        if (setup.root) {
            // As root a session keeps its files in the system's folders (/etc/housewerk, /var/lib/housewerk).
            setup.bord_config_dir = platform::join_path(session->locations().config_dir, kBordFolder);
            setup.bord_state_dir = platform::join_path(session->locations().state_dir, kBordFolder);
        }
        if (!session->catalog().users.empty()) {
            setup.account = session->catalog().users.front().account.name;
            setup.home = session->catalog().users.front().environment.home;
        }
    }
    return setup;
}

void log_tui_setup(const TuiSetup& setup, TuiLog& log) {
    if (setup.root) {
        log.info(
            tr("Running as root: the file manager is read-only. The folder actions still clean through "
               "Housewerk's checks."));
        if (setup.bord_config_dir.empty() || setup.bord_state_dir.empty()) {
            log.warn(
                tr("Running as root without Housewerk's system folders: the terminal UI's settings and badges are "
                   "not kept after it closes."));
        }
    }
    if (setup.account.empty()) {
        log.warn(tr("Housewerk works for no account in this run: the folder actions of the file manager are refused."));
    } else {
        log.info(fill(tr("Housewerk works for {0} in this run: the folder actions empty folders as {0}'s items."),
                      {setup.account}));
    }
    const std::size_t shown{std::min(setup.file_systems.size(), kMaxSpaceMetrics)};
    if (shown == 0U) {
        log.warn(tr("No local file system was found: the dashboard shows no space gauge."));
    } else {
        std::string points{};
        for (std::size_t index{0U}; index < shown; ++index) {
            points +=
                (index == 0U) ? setup.file_systems[index].mount_point : (", " + setup.file_systems[index].mount_point);
        }
        log.info(fill(tr("Space shown on the dashboard for: {0}"), {points}));
        if (setup.file_systems.size() > shown) {
            log.info(fill(tr("{0} more local file systems are not shown; Explore shows any folder."),
                          {std::to_string(setup.file_systems.size() - shown)}));
        }
    }
    if (setup.history_file.empty()) {
        log.info(tr("No history was found: the dashboard does not show what Housewerk freed."));
    }
}

bord::app::AppOptions tui_app_options(const TuiSetup& setup) {
    bord::app::AppOptions options{};
    options.files_read_only = setup.root;
    if (setup.root) {
        if (setup.bord_config_dir.empty() || setup.bord_state_dir.empty()) {
            options.persist = false;  // no folder of root's own is known: remember nothing rather than write elsewhere
        } else {
            options.config_dir = setup.bord_config_dir;
            options.state_dir = setup.bord_state_dir;
        }
    }
    return options;
}

void open_at_edited_file(bord::app::App& app, const std::string& edited) noexcept {
    app.push(bord::app::make_hub_scene());
    app.push(bord::app::make_files_scene(std::string{platform::parent_of(edited)}));
}

takt::Status build_tui_registry(TuiShared& shared, const TuiSetup& setup, bord::host::Registry& registry) noexcept {
    takt::Status status{add_cleaner_commands(shared, registry)};
    if (takt::is_ok(status)) {
        status = add_feature_commands(shared, setup, registry);
    }
    if (takt::is_ok(status)) {
        status = add_metrics(shared, setup, registry);
    }
    if (takt::is_ok(status)) {
        status = add_file_actions(shared, setup, registry);
    }
    if (takt::is_ok(status)) {
        status = add_milestones(setup, registry);
    }
    return status;
}

}  // namespace house::cli
