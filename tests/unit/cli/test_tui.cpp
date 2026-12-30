// `housewerk tui`: the bordwerk registry built from Housewerk, the words each bordwerk command becomes, the runner of
// the command line's commands, the folder action (only on folders inside this test's own temporary folder) and the app
// driven headless.

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "bord/app/app.hpp"
#include "bord/app/scenes.hpp"
#include "bord/host/command.hpp"
#include "bord/host/registry.hpp"
#include "bord/log/inbox.hpp"
#include "bord/log/level.hpp"
#include "bord/log/source.hpp"
#include "bord/log/store.hpp"
#include "bord/term/cell_buffer.hpp"
#include "bord/term/memory_backend.hpp"
#include "bord/term/utf8.hpp"
#include "cli/tui_host.hpp"
#include "cli/tui_run.hpp"
#include "platform/fs_delete.hpp"
#include "takt/cli/command_line.hpp"
#include "takt/core/status.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using bord::host::ParamSpec;
using house::cli::cli_tokens;
using house::cli::folder_items_json;
using house::cli::TuiSetup;
using house::cli::TuiShared;

namespace {

using namespace std::chrono_literals;

/// Keeps what a run writes. Thread-safe: a scan reports progress from its lanes.
class Recorder final : public bord::host::Output {
public:
    Recorder() noexcept = default;
    ~Recorder() = default;
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;
    Recorder(Recorder&&) = delete;
    Recorder& operator=(Recorder&&) = delete;

    void line(const std::string_view text) noexcept override {
        const std::scoped_lock lock{mutex_};
        text_.append(text);
        text_ += '\n';
    }
    void progress(const float /*ratio*/, const std::string_view /*label*/) noexcept override {}
    [[nodiscard]] std::string text() const {
        const std::scoped_lock lock{mutex_};
        return text_;
    }

private:
    mutable std::mutex mutex_;
    std::string text_;
};

/// Drains @p log: each line as "LEVEL text", oldest first.
[[nodiscard]] std::vector<std::string> drain_log(house::cli::TuiLog& log) {
    std::vector<std::string> lines{};
    static_cast<void>(log.inbox().drain(
        [](const bord::log::InboxLine& line, void* const context) noexcept {
            static_cast<std::vector<std::string>*>(context)->push_back(std::string{bord::log::to_string(line.level)} +
                                                                       " " + std::string{line.text});
        },
        &lines, house::cli::TuiLog::kCapacity));
    return lines;
}

[[nodiscard]] bool has_line(const std::vector<std::string>& lines, const std::string_view needle) {
    bool found{false};
    for (const std::string& line : lines) {
        found = found || (line.find(needle) != std::string::npos);
    }
    if (!found) {
        std::printf("no log line has \"%.*s\" in:\n", static_cast<int>(needle.size()), needle.data());
        for (const std::string& line : lines) {
            std::printf("  %s\n", line.c_str());
        }
    }
    return found;
}

[[nodiscard]] bord::host::Invocation invocation_of(const bord::host::CommandSpec& spec,
                                                   const std::vector<std::pair<std::string, std::string>>& values,
                                                   const bord::host::CancelToken& cancel) {
    bord::host::Invocation invocation{};
    std::string error{};
    const takt::Status status{bord::host::make_invocation(
        spec, takt::Span<const std::pair<std::string, std::string>>{values.data(), values.size()}, cancel, invocation,
        error)};
    CHECK(status == takt::Status::kOk);
    return invocation;
}

/// A setup that names no real account or file: for the tests that only build the registry.
[[nodiscard]] TuiSetup fixture_setup() {
    TuiSetup setup{};
    house::platform::Mount root{};
    root.mount_point = "/";
    root.kind = house::platform::FsKind::kLocal;
    setup.file_systems.push_back(root);
    setup.history_file = "/nonexistent/history.jsonl";
    setup.account = "tester";
    setup.home = "/nonexistent/home";
    return setup;
}

[[nodiscard]] bool write_text(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool ok{(stream != nullptr) && (std::fwrite(text.data(), 1U, text.size(), stream) == text.size())};
    return (stream != nullptr) && (std::fclose(stream) == 0) && ok;
}

[[nodiscard]] bool exists(const std::string& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

[[nodiscard]] std::string row_text(const bord::app::App& app, const std::uint16_t y) {
    const bord::term::CellBuffer& buffer{app.screen().back()};
    std::string text{};
    for (std::uint16_t x{0U}; x < buffer.columns(); ++x) {
        const bord::term::Cell* const cell{buffer.cell(x, y)};
        if ((cell != nullptr) && (cell->width != 0U)) {
            bord::term::append_utf8(cell->ch, text);
        }
    }
    return text;
}

[[nodiscard]] bool screen_contains(const bord::app::App& app, const std::string_view needle) {
    for (std::uint16_t y{0U}; y < app.screen().back().rows(); ++y) {
        if (row_text(app, y).find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

void dump(const bord::app::App& app) {
    const char* const flag{std::getenv("HOUSE_TEST_DUMP")};  // NOLINT(concurrency-mt-unsafe): no thread sets it
    if ((flag != nullptr) && (flag[0] == '1')) {
        for (std::uint16_t y{0U}; y < app.screen().back().rows(); ++y) {
            std::printf("|%s\n", row_text(app, y).c_str());
        }
    }
}

}  // namespace

TEST_CASE(tui_registry_has_the_commands_metrics_actions_and_milestones) {
    TuiShared shared{};
    const TuiSetup setup{fixture_setup()};
    bord::host::Registry registry{"Housewerk", "tagline"};
    REQUIRE(house::cli::build_tui_registry(shared, setup, registry) == takt::Status::kOk);

    for (const char* const name :
         {"scan", "plan", "clean", "explore", "list-all", "memory", "free-memory", "network-watch", "check-processes",
          "check-space", "history", "network-usage", "network-ports", "network-connections", "network-who"}) {
        CHECK(registry.find_command(name) != nullptr);
    }
    // What changes the system asks first; what only reads does not.
    CHECK(registry.find_command("clean")->confirm);
    CHECK(registry.find_command("free-memory")->confirm);
    CHECK(!registry.find_command("scan")->confirm);
    CHECK(!registry.find_command("plan")->confirm);
    CHECK(!registry.find_command("network-ports")->confirm);
    REQUIRE(registry.find_command("network-close") != nullptr);
    CHECK(registry.find_command("network-close")->confirm);  // it changes the system: bordwerk asks first
    REQUIRE(registry.find_command("send-signal") != nullptr);
    CHECK(registry.find_command("send-signal")->confirm);
    CHECK(registry.find_command("send-signal")->params.size() == 2U);
    CHECK(registry.find_command("processes") != nullptr);
    CHECK(registry.find_command("processes-watch") != nullptr);
    CHECK(!registry.find_command("processes-watch")->confirm);

    // Packages are never a choice of plan or clean: they are named one by one on the command line.
    for (const ParamSpec& param : registry.find_command("clean")->params) {
        if (param.name == "selection") {
            CHECK(param.default_value == "safe");
            for (const std::string& choice : param.choices) {
                CHECK(choice != "packages");
            }
        }
    }

    CHECK(registry.find_metric("space:/") != nullptr);
    CHECK(registry.find_metric("housewerk.reclaimable") != nullptr);
    CHECK(registry.find_metric("memory.available") != nullptr);
    CHECK(registry.find_metric("memory.pressure") != nullptr);
    CHECK(registry.find_metric("cpu.used") != nullptr);
    CHECK(registry.find_metric("cpu.load") != nullptr);
    CHECK(registry.find_metric("network.in") != nullptr);
    CHECK(registry.find_metric("network.out") != nullptr);
    CHECK(registry.find_metric("network.connections") != nullptr);
    CHECK(registry.find_metric("housewerk.freed") != nullptr);
    CHECK(registry.file_actions().size() == 3U);  // empty to the trash, empty for good, edit
    for (const bord::host::FileActionSpec& action : registry.file_actions()) {
        if (action.name == "housewerk.edit") {
            continue;  // opens the editor, which asks before saving: no question first, files only
        }
        CHECK(action.confirm);  // emptying a folder deletes: asked first
        CHECK(action.applies == bord::host::Applies::kDirectories);
    }
    CHECK(!registry.milestones().empty());

    // Without a history there is nothing to count freed space from: no such metric, and no milestone on it.
    TuiShared other{};
    TuiSetup bare{fixture_setup()};
    bare.history_file.clear();
    bord::host::Registry without{"Housewerk", "tagline"};
    REQUIRE(house::cli::build_tui_registry(other, bare, without) == takt::Status::kOk);
    CHECK(without.find_metric("housewerk.freed") == nullptr);
    for (const bord::host::MilestoneSpec& milestone : without.milestones()) {
        CHECK(milestone.target != "housewerk.freed");
    }
}

TEST_CASE(tui_reclaimable_metric_shows_the_last_scan) {
    TuiShared shared{};
    bord::host::Registry registry{"Housewerk", "tagline"};
    REQUIRE(house::cli::build_tui_registry(shared, fixture_setup(), registry) == takt::Status::kOk);
    const bord::host::MetricSpec* const metric{registry.find_metric("housewerk.reclaimable")};
    REQUIRE(metric != nullptr);
    bord::host::MetricSample before{};
    CHECK(metric->sample(before) == takt::Status::kOk);
    CHECK(before.text.find("Scan") != std::string::npos);

    shared.scan_bytes.store(static_cast<std::uint64_t>(3U) * 1024U * 1024U * 1024U);
    shared.scan_items.store(7U);
    shared.has_scan.store(true);
    bord::host::MetricSample after{};
    CHECK(metric->sample(after) == takt::Status::kOk);
    CHECK(after.value > 2.99);
    CHECK(after.value < 3.01);
    CHECK(after.text.find("7 items") != std::string::npos);
}

TEST_CASE(tui_tokens_are_the_command_lines_words) {
    const bord::host::CancelToken cancel{};
    bord::host::CommandSpec spec{};
    spec.name = "clean";
    spec.params.push_back(ParamSpec::choice("selection", "Items", {"ticked", "safe", "developer"}, "safe"));
    spec.params.push_back(ParamSpec::path("mount", "File system"));
    spec.params.push_back(ParamSpec::flag("dry-run", "Dry run"));
    spec.params.push_back(ParamSpec::flag("trash", "Trash"));
    spec.run = [](const bord::host::Invocation&, bord::host::Output&) noexcept { return takt::Status::kOk; };

    const bord::host::Invocation defaults{invocation_of(spec, {}, cancel)};
    CHECK(cli_tokens(spec.params, defaults, {}, {"--yes"}) == (std::vector<std::string>{"--group=safe", "--yes"}));

    const bord::host::Invocation ticked{
        invocation_of(spec, {{"selection", "ticked"}, {"mount", "/srv"}, {"dry-run", "true"}}, cancel)};
    CHECK(cli_tokens(spec.params, ticked, {}, {}) ==
          (std::vector<std::string>{"--ticked", "--mount=/srv", "--dry-run"}));

    bord::host::CommandSpec scan{};
    scan.name = "scan";
    scan.params.push_back(ParamSpec::choice("group", "Group", {"all", "safe"}, "all"));
    scan.run = spec.run;
    CHECK(cli_tokens(scan.params, invocation_of(scan, {}, cancel), {}, {}).empty());
    CHECK(cli_tokens(scan.params, invocation_of(scan, {{"group", "safe"}}, cancel), {}, {}) ==
          (std::vector<std::string>{"--group=safe"}));

    bord::host::CommandSpec explore{};
    explore.name = "explore";
    explore.params.push_back(ParamSpec::integer("depth", "Depth", 2, 0, 64));
    explore.params.push_back(ParamSpec::path("path", "Folder", "/srv"));
    explore.run = spec.run;
    // The positional parameter comes first, without a name.
    CHECK(cli_tokens(explore.params, invocation_of(explore, {}, cancel), "path", {}) ==
          (std::vector<std::string>{"/srv", "--depth=2"}));
}

TEST_CASE(tui_folder_items_refuse_what_the_catalog_would_read_as_patterns) {
    std::string problem{};
    CHECK(!folder_items_json({}, problem).has_value());
    CHECK(!folder_items_json({"relative/path"}, problem).has_value());
    CHECK(!folder_items_json({"/"}, problem).has_value());
    CHECK(!folder_items_json({"/srv/a/../b"}, problem).has_value());
    CHECK(!folder_items_json({"/srv/a/*"}, problem).has_value());
    CHECK(!folder_items_json({"/srv/a/$HOME"}, problem).has_value());
    CHECK(!folder_items_json({"/srv/a/~x"}, problem).has_value());
    CHECK(!folder_items_json({"/srv/a[1]"}, problem).has_value());
    CHECK(!problem.empty());
    const std::vector<std::string> many(house::cli::kMaxActionFolders + 1U, "/srv/x");
    CHECK(!folder_items_json(many, problem).has_value());

    const house::Expected<std::string> json{folder_items_json({"/srv/build", "/srv/my files"}, problem)};
    REQUIRE(json.has_value());
    CHECK(json.value().find("\"custom.tui.folder-1\"") != std::string::npos);
    CHECK(json.value().find("\"custom.tui.folder-2\"") != std::string::npos);
    CHECK(json.value().find("\"delete-contents\"") != std::string::npos);
    CHECK(json.value().find("\"personal\"") != std::string::npos);
    CHECK(json.value().find("/srv/my files") != std::string::npos);
}

TEST_CASE(tui_runs_a_command_of_the_command_line) {
    const test::TempDirectory folder{};
    REQUIRE(!folder.path().empty());
    REQUIRE(::mkdir((folder.path() + "/inside").c_str(), 0700) == 0);
    REQUIRE(write_text(folder.path() + "/inside/file", std::string(8192U, 'x')));

    TuiShared shared{};
    const bord::host::CancelToken cancel{};
    Recorder out{};
    CHECK(house::cli::run_cli_command(shared, "explore", {folder.path(), "--depth=1"}, false, cancel, out) ==
          takt::Status::kOk);
    CHECK(out.text().find("inside") != std::string::npos);
    // bordwerk's log panel gets the command line, its start and its end from Housewerk (the output itself goes to
    // Output).
    std::vector<std::string> lines{drain_log(shared.log)};
    CHECK(has_line(lines, "INFO housewerk explore " + folder.path() + " --depth=1: started"));
    CHECK(has_line(lines, "INFO housewerk explore " + folder.path() + " --depth=1: finished in "));

    // A bad option is the command's own error, written to the same Output.
    Recorder bad{};
    CHECK(house::cli::run_cli_command(shared, "explore", {"--top=0"}, false, cancel, bad) ==
          takt::Status::kInvalidArgument);
    CHECK(bad.text().find("error: explore") != std::string::npos);
    lines = drain_log(shared.log);
    CHECK(has_line(lines, "ERROR housewerk explore --top=0: failed after "));

    // One command at a time.
    Recorder busy{};
    {
        const std::scoped_lock running{shared.running};
        CHECK(house::cli::run_cli_command(shared, "explore", {folder.path()}, false, cancel, busy) ==
              takt::Status::kAlreadyRunning);
    }
    CHECK(busy.text().find("Another Housewerk command") != std::string::npos);
    lines = drain_log(shared.log);
    CHECK(lines.size() == 1U);  // refused before it started
    CHECK(has_line(lines,
                   "WARN housewerk explore " + folder.path() + ": not started, another Housewerk command is running"));

    // Cancelled before it starts: reported as interrupted.
    bord::host::CancelToken cancelled{};
    cancelled.cancel();
    Recorder stopped{};
    CHECK(house::cli::run_cli_command(shared, "explore", {folder.path()}, false, cancelled, stopped) ==
          takt::Status::kInterrupted);
    lines = drain_log(shared.log);
    CHECK(has_line(lines, "WARN housewerk explore " + folder.path() + ": stopped after "));

    Recorder unknown{};
    CHECK(house::cli::run_cli_command(shared, "no-such-command", {}, false, cancel, unknown) ==
          takt::Status::kNotFound);
    lines = drain_log(shared.log);
    CHECK(has_line(lines, "ERROR housewerk no-such-command: failed after "));

    // A word with a space is quoted, as a person would type it.
    Recorder spaced{};
    static_cast<void>(
        house::cli::run_cli_command(shared, "explore", {folder.path() + "/no such folder"}, false, cancel, spaced));
    lines = drain_log(shared.log);
    CHECK(has_line(lines, "housewerk explore \"" + folder.path() + "/no such folder\": started"));
}

TEST_CASE(tui_setup_is_written_to_the_log) {
    TuiShared shared{};
    house::cli::log_tui_setup(fixture_setup(), shared.log);
    std::vector<std::string> lines{drain_log(shared.log)};
    CHECK(has_line(lines, "INFO Housewerk works for tester in this run"));
    CHECK(has_line(lines, "INFO Space shown on the dashboard for: /"));
    CHECK(lines.size() == 2U);  // not root, and a history file

    TuiSetup bare{};  // root, without system folders, account, local file system or history
    bare.root = true;
    house::cli::log_tui_setup(bare, shared.log);
    lines = drain_log(shared.log);
    CHECK(has_line(lines, "INFO Running as root: the file manager is read-only."));
    CHECK(has_line(lines, "WARN Running as root without Housewerk's system folders"));
    CHECK(has_line(lines, "WARN Housewerk works for no account in this run"));
    CHECK(has_line(lines, "WARN No local file system was found"));
    CHECK(has_line(lines, "INFO No history was found"));

    TuiSetup many{fixture_setup()};
    for (std::size_t index{0U}; index < house::cli::kMaxSpaceMetrics; ++index) {
        house::platform::Mount mount{};
        mount.mount_point = "/m" + std::to_string(index);
        mount.kind = house::platform::FsKind::kLocal;
        many.file_systems.push_back(mount);
    }
    house::cli::log_tui_setup(many, shared.log);
    lines = drain_log(shared.log);
    CHECK(has_line(lines, "INFO Space shown on the dashboard for: /, /m0, /m1, /m2, /m3, /m4"));
    CHECK(has_line(lines, "INFO 1 more local file systems are not shown"));
}

// The folder action through the real engine, on a folder inside this test's own temporary folder: it is emptied and
// kept, and its neighbour is left alone. The history and the log go where XDG_STATE_HOME points (tests/CMakeLists.txt
// sets it to the build folder).
TEST_CASE(tui_folder_action_empties_only_the_chosen_folder) {
    if (::geteuid() == 0U) {
        return;  // as root the run works for the invoking account; not run as root on a development machine
    }
    const test::TempDirectory folder{};
    REQUIRE(!folder.path().empty());
    const house::Expected<std::string> real{house::platform::real_path_of(folder.path())};
    REQUIRE(real.has_value());
    const std::string& base{real.value()};
    REQUIRE(::mkdir((base + "/data").c_str(), 0700) == 0);
    REQUIRE(::mkdir((base + "/data/sub").c_str(), 0700) == 0);
    REQUIRE(write_text(base + "/data/a", "a"));
    REQUIRE(write_text(base + "/data/sub/b", "b"));
    REQUIRE(write_text(base + "/kept", "k"));
    REQUIRE(::mkdir((base + "/tmp").c_str(), 0700) == 0);

    takt::CommandLine<4U> commands{};
    const house::cli::CliContext context{commands, false};
    TuiSetup setup{house::cli::detect_tui_setup(context)};
    REQUIRE(!setup.account.empty());
    setup.temp_parent = base + "/tmp";
    TuiShared shared{};
    bord::host::Registry registry{"Housewerk", "tagline"};
    REQUIRE(house::cli::build_tui_registry(shared, setup, registry) == takt::Status::kOk);

    const bord::host::FileActionSpec* empty{nullptr};
    for (const bord::host::FileActionSpec& action : registry.file_actions()) {
        if (action.name == "housewerk.empty") {
            empty = &action;
        }
    }
    REQUIRE(empty != nullptr);
    const std::vector<std::string> paths{base + "/data"};
    Recorder out{};
    const takt::Status status{empty->run(takt::Span<const std::string>{paths.data(), paths.size()}, out)};
    if (status != takt::Status::kOk) {
        std::printf("%s", out.text().c_str());
    }
    CHECK(status == takt::Status::kOk);
    const std::vector<std::string> lines{drain_log(shared.log)};
    CHECK(has_line(lines, "INFO Emptying for good, as " + setup.account + "'s items: " + base + "/data"));
    CHECK(has_line(lines, "housewerk clean --custom-items="));
    CHECK(exists(base + "/data"));
    CHECK(!exists(base + "/data/a"));
    CHECK(!exists(base + "/data/sub"));
    CHECK(exists(base + "/kept"));
    // The item file and its private folder are gone: the folder they were made in is empty again.
    CHECK(::rmdir((base + "/tmp").c_str()) == 0);
}

namespace {

/// Steps @p app (bounded) until @p needle is on its screen: commands run on bordwerk's workers.
[[nodiscard]] bool wait_for(bord::app::App& app, const std::string_view needle) {
    for (std::size_t frame{0U}; frame < 600U; ++frame) {
        if (app.step(33ms) != takt::Status::kOk) {
            return false;
        }
        if (screen_contains(app, needle)) {
            return true;
        }
        std::this_thread::sleep_for(5ms);
    }
    return false;
}

}  // namespace

TEST_CASE(tui_app_runs_headless_with_housewerks_registry) {
    const test::TempDirectory folder{};
    REQUIRE(!folder.path().empty());
    REQUIRE(::mkdir((folder.path() + "/inside-the-fixture").c_str(), 0700) == 0);
    REQUIRE(write_text(folder.path() + "/inside-the-fixture/file", std::string(8192U, 'x')));

    TuiShared shared{};
    TuiSetup setup{fixture_setup()};
    setup.home = folder.path();  // where Explore starts
    bord::host::Registry registry{"Housewerk", "Find what fills your disks"};
    REQUIRE(house::cli::build_tui_registry(shared, setup, registry) == takt::Status::kOk);
    bord::term::MemoryBackend backend{bord::term::Size{120U, 40U}};
    bord::app::AppOptions options{};
    options.persist = false;
    options.has_color_depth = true;
    options.color_depth = bord::term::ColorDepth::kIndexed256;
    options.worker_threads = 1U;
    options.log_sources.push_back(bord::log::log_source(shared.log.inbox()));
    bord::app::App app{registry, backend, options};
    app.push(bord::app::make_hub_scene());
    REQUIRE(app.start() == takt::Status::kOk);
    CHECK(wait_for(app, "Clean"));
    CHECK(screen_contains(app, "Explore"));
    dump(app);

    // Explore with the form's defaults, started with Ctrl+R: the command line's explore, its table on bordwerk's
    // screen.
    const bord::host::CommandSpec* const explore{registry.find_command("explore")};
    REQUIRE(explore != nullptr);
    app.push(bord::app::make_runner_scene(*explore));
    CHECK(wait_for(app, "Rows per folder"));
    backend.push_input("\x12");
    CHECK(wait_for(app, "inside-the-fixture"));
    dump(app);
    // Housewerk's lines reach bordwerk's log (the panel and the Log scene) through the source in the options, as INFO:
    // no pane shows them. The command's output, which the runner's pane lists, is DEBUG there, hidden by default.
    bool logged{false};
    for (std::size_t frame{0U}; !logged && (frame < 600U); ++frame) {
        static_cast<void>(app.step(33ms));
        for (std::size_t index{0U}; index < app.log_store().size(); ++index) {
            const bord::log::StoredLine& line{app.log_store().line(index)};
            logged = logged || ((line.level == bord::log::Level::kInfo) &&
                                (line.text.find("housewerk explore") != std::string::npos) &&
                                (line.text.find(": finished in ") != std::string::npos));
        }
    }
    CHECK(logged);
    bool output_seen{false};
    bool output_debug{true};
    for (std::size_t index{0U}; index < app.log_store().size(); ++index) {
        const bord::log::StoredLine& line{app.log_store().line(index)};
        if ((line.text.rfind("[explore] ", 0U) == 0U) && (line.text.find("inside-the-fixture") != std::string::npos)) {
            output_seen = true;
            output_debug = output_debug && (line.level == bord::log::Level::kDebug);
        }
    }
    CHECK(output_seen);
    CHECK(output_debug);

    app.replace(bord::app::make_dashboard_scene());
    CHECK(wait_for(app, "Used on /"));
    CHECK(screen_contains(app, "Memory available"));
    dump(app);
    app.stop();
}

TEST_CASE(tui_app_options_follow_who_runs_it) {
    const TuiSetup user{fixture_setup()};
    const bord::app::AppOptions as_user{house::cli::tui_app_options(user)};
    CHECK(!as_user.files_read_only);
    CHECK(as_user.persist);
    CHECK(as_user.config_dir.empty());  // bordwerk's default: the user's XDG folders
    CHECK(as_user.state_dir.empty());

    TuiSetup root{fixture_setup()};
    root.root = true;
    root.bord_config_dir = "/etc/housewerk/tui";
    root.bord_state_dir = "/var/lib/housewerk/tui";
    const bord::app::AppOptions as_root{house::cli::tui_app_options(root)};
    CHECK(as_root.files_read_only);
    CHECK(as_root.persist);
    CHECK(as_root.config_dir == "/etc/housewerk/tui");  // never a home that sudo kept
    CHECK(as_root.state_dir == "/var/lib/housewerk/tui");

    root.bord_state_dir.clear();
    const bord::app::AppOptions nowhere{house::cli::tui_app_options(root)};
    CHECK(nowhere.files_read_only);
    CHECK(!nowhere.persist);  // no folder of root's own: nothing is written
}

TEST_CASE(tui_as_root_has_a_read_only_file_manager) {
    // root's options, with this test's folders in place of /etc/housewerk and /var/lib/housewerk: runs as a user.
    const test::TempDirectory folder{};
    REQUIRE(!folder.path().empty());
    const std::string start{folder.path() + "/start"};
    REQUIRE(::mkdir(start.c_str(), 0700) == 0);
    REQUIRE(write_text(start + "/victim.txt", "stays"));
    TuiSetup setup{fixture_setup()};
    setup.root = true;
    setup.bord_config_dir = folder.path() + "/config";
    setup.bord_state_dir = folder.path() + "/state";
    TuiShared shared{};
    bord::host::Registry registry{"Housewerk", "Find what fills your disks"};
    REQUIRE(house::cli::build_tui_registry(shared, setup, registry) == takt::Status::kOk);
    bord::app::AppOptions options{house::cli::tui_app_options(setup)};
    options.has_color_depth = true;
    options.color_depth = bord::term::ColorDepth::kIndexed256;
    options.worker_threads = 1U;
    bord::term::MemoryBackend backend{bord::term::Size{120U, 40U}};
    bord::app::App app{registry, backend, options};
    app.push(bord::app::make_hub_scene());
    REQUIRE(app.start() == takt::Status::kOk);
    CHECK(wait_for(app, "Browse (read-only)"));
    dump(app);

    app.push(bord::app::make_files_scene(start));
    REQUIRE(wait_for(app, "victim.txt"));
    backend.push_input("\x1b[B");  // from ".." to victim.txt
    static_cast<void>(app.step(33ms));
    backend.push_input("d");
    CHECK(wait_for(app, "Read-only file manager"));
    backend.push_input("\r");
    for (int i{0}; i < 20; ++i) {
        static_cast<void>(app.step(33ms));
        std::this_thread::sleep_for(5ms);
    }
    dump(app);
    CHECK(exists(start + "/victim.txt"));
    app.settings().show_hidden = !app.settings().show_hidden;  // bordwerk writes only what has changed
    app.stop();
    CHECK(exists(folder.path() + "/config/settings.json"));  // bordwerk wrote to the folder it was given
}

TEST_CASE(tui_comes_back_from_the_editor_in_the_files_folder) {
    const test::TempDirectory folder{};
    REQUIRE(!folder.path().empty());
    REQUIRE(write_text(folder.path() + "/edited.txt", "text"));
    const TuiSetup setup{fixture_setup()};
    TuiShared shared{};
    bord::host::Registry registry{"Housewerk", "Find what fills your disks"};
    REQUIRE(house::cli::build_tui_registry(shared, setup, registry) == takt::Status::kOk);
    bord::app::AppOptions options{};
    options.persist = false;
    options.has_color_depth = true;
    options.color_depth = bord::term::ColorDepth::kIndexed256;
    options.worker_threads = 1U;
    bord::term::MemoryBackend backend{bord::term::Size{120U, 40U}};
    bord::app::App app{registry, backend, options};
    house::cli::open_at_edited_file(app, folder.path() + "/edited.txt");
    CHECK(app.depth() == 2U);  // the hub is under it, so leaving the file manager does not quit
    REQUIRE(app.start() == takt::Status::kOk);
    CHECK(wait_for(app, "edited.txt"));
    dump(app);
    app.stop();
}

TEST_CASE(tui_connect_opens_a_server_with_fixed_words_after_its_name) {
    const std::vector<std::string> plain{house::cli::remote_tui_arguments({"admin@web1", false}, "/usr/bin/ssh")};
    REQUIRE(plain.size() >= 4U);
    CHECK(plain.front() == "/usr/bin/ssh");
    CHECK(plain[1] == "-t");
    CHECK(std::find(plain.begin(), plain.end(), "BatchMode=yes") == plain.end());  // a terminal: prompts may come
    const auto dashes{std::find(plain.begin(), plain.end(), "--")};
    REQUIRE(dashes != plain.end());
    CHECK(std::vector<std::string>(dashes + 1, plain.end()) ==
          (std::vector<std::string>{"admin@web1", "housewerk", "tui"}));
    const std::vector<std::string> root{house::cli::remote_tui_arguments({"web1", true}, "/usr/bin/ssh")};
    CHECK(std::vector<std::string>(root.end() - 4, root.end()) ==
          (std::vector<std::string>{"web1", "sudo", "housewerk", "tui"}));
}

TEST_CASE(tui_connect_form_checks_the_server_and_asks_the_tui_to_end) {
    TuiShared shared{};
    TuiSetup setup{fixture_setup()};
    setup.recent = {{"db2", true}, {"web1", false}};
    bord::host::Registry registry{"Housewerk", "tagline"};
    REQUIRE(house::cli::build_tui_registry(shared, setup, registry) == takt::Status::kOk);
    const bord::host::CommandSpec* const connect{registry.find_command("connect")};
    REQUIRE(connect != nullptr);
    REQUIRE(connect->params.size() == 2U);
    CHECK(connect->params[0].default_value == "db2");  // the newest server, as it was used
    CHECK(connect->params[1].default_value == "true");
    CHECK(connect->params[0].help.find("web1") != std::string::npos);

    const bord::host::CancelToken cancel{};
    bord::host::Invocation bad{};
    bord::host::InvocationBuilder::set(bad, {{"server", "-oProxyCommand=x"}, {"sudo", "false"}}, cancel,
                                       {bord::host::ParamKind::kText, bord::host::ParamKind::kFlag});
    Recorder refused{};
    CHECK(connect->run(bad, refused) == takt::Status::kInvalidArgument);
    CHECK(refused.text().find("dash") != std::string::npos);
    {
        const std::scoped_lock lock{shared.connect_mutex};
        CHECK(!shared.connect_requested);
    }

    bord::host::Invocation good{};
    bord::host::InvocationBuilder::set(good, {{"server", "admin@web1"}, {"sudo", "true"}}, cancel,
                                       {bord::host::ParamKind::kText, bord::host::ParamKind::kFlag});
    Recorder accepted{};
    CHECK(connect->run(good, accepted) == takt::Status::kOk);  // no App in a test: nothing to end
    const std::scoped_lock lock{shared.connect_mutex};
    CHECK(shared.connect_requested);
    CHECK(shared.connect_to == (house::core::RemoteHost{"admin@web1", true}));
}

TEST_CASE(tui_sudo_asks_the_tui_to_end_and_is_not_offered_as_root) {
    TuiShared shared{};
    TuiSetup setup{fixture_setup()};
    bord::host::Registry registry{"Housewerk", "tagline"};
    REQUIRE(house::cli::build_tui_registry(shared, setup, registry) == takt::Status::kOk);
    const bord::host::CommandSpec* const sudo{registry.find_command("sudo")};
    REQUIRE(sudo != nullptr);
    CHECK(sudo->params.empty());  // no password field: sudo asks in the terminal itself
    const bord::host::CancelToken cancel{};
    bord::host::Invocation invocation{};
    bord::host::InvocationBuilder::set(invocation, {}, cancel, {});
    Recorder out{};
    CHECK(sudo->run(invocation, out) == takt::Status::kOk);  // no App in a test: nothing to end
    {
        const std::scoped_lock lock{shared.connect_mutex};
        CHECK(shared.sudo_requested);
        CHECK(!shared.connect_requested);
    }

    TuiShared as_root{};
    setup.root = true;
    bord::host::Registry root_registry{"Housewerk", "tagline"};
    REQUIRE(house::cli::build_tui_registry(as_root, setup, root_registry) == takt::Status::kOk);
    CHECK(root_registry.find_command("sudo") == nullptr);
}

TEST_CASE(tui_says_how_to_become_root_when_a_command_needed_it) {
    // plan only reads; the system group needs root, so a run without root leaves its items out and says how.
    TuiShared shared{};
    const bord::host::CancelToken cancel{};
    Recorder out{};
    CHECK(house::cli::run_cli_command(shared, "plan", {"--group=system"}, false, cancel, out) == takt::Status::kOk);
    const bool hint{out.text().find("Run as root (sudo)") != std::string::npos};
    if (::geteuid() == 0U) {
        CHECK(!hint);
    } else {
        CHECK(hint);
    }
}

TEST_CASE(tui_edit_action_asks_the_tui_to_hand_the_file_to_the_editor) {
    TuiShared shared{};
    const TuiSetup setup{fixture_setup()};
    bord::host::Registry registry{"Housewerk", "tagline"};
    REQUIRE(house::cli::build_tui_registry(shared, setup, registry) == takt::Status::kOk);
    const bord::host::FileActionSpec* edit{nullptr};
    for (const bord::host::FileActionSpec& action : registry.file_actions()) {
        if (action.name == "housewerk.edit") {
            edit = &action;
        }
    }
    REQUIRE(edit != nullptr);
    CHECK(edit->applies == bord::host::Applies::kFiles);
    CHECK(!edit->multiple);
    CHECK(edit->opens);  // Enter on a file opens it in the editor
    const std::vector<std::string> two{"/a", "/b"};
    Recorder refused{};
    CHECK(edit->run(takt::Span<const std::string>{two.data(), two.size()}, refused) == takt::Status::kInvalidArgument);
    const std::vector<std::string> one{"/etc/hostname"};
    Recorder out{};
    CHECK(edit->run(takt::Span<const std::string>{one.data(), one.size()}, out) == takt::Status::kOk);
    const std::scoped_lock lock{shared.connect_mutex};
    CHECK(shared.edit_requested);
    CHECK(shared.edit_path == "/etc/hostname");
}
