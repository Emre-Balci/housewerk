// housewerk-gui: the window. A docking shell with a menu and a status bar; the engine runs on a backend (in this
// process, as root in `housewerk serve --stdio` started through pkexec, or on another machine through ssh), whose
// events the frame loop takes once per frame into the window's state. The window itself never runs as root.
//
// Arguments:
//   --frames=N  draw N frames and exit (tests). Without a display it then exits with 77, which CTest reports as
//               skipped, instead of 1.
//   --screenshot=FILE  with --frames: after the last frame, save what the window shows as a PPM image (to check the
//               window without a person looking at it; written once, at exit, never while the window runs).
//   --preview-plan  with --frames: when the first scan ends, ask for a dry-run plan of the ticked items, so the
//               screenshot shows the plan window. A plan only reads; nothing here ever cleans.
//   --preview-connect  with --frames: open the "Connect to a server" dialog, so the screenshot shows it. It never
//               connects.

#define GLFW_INCLUDE_NONE
#include <GL/gl.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "core/app_info.hpp"
#include "core/text.hpp"
#include "gui/app_state.hpp"
#include "gui/cleaner_panel.hpp"
#include "gui/engine_menu.hpp"
#include "gui/gui_context.hpp"
#include "gui/in_process_backend.hpp"
#include "gui/label.hpp"
#include "gui/process_backend.hpp"
#include "gui/remote_hosts.hpp"
#include "gui/settings_panel.hpp"
#include "gui/switching_backend.hpp"
#include "platform/output.hpp"
#include "platform/spawn.hpp"
#include "server/engine_setup.hpp"
#include "takt/cli/command_line.hpp"
#include "takt/core/assert.hpp"

namespace {

using house::core::fill;
using house::core::tr;

constexpr int kExitOk{0};
constexpr int kExitFailure{1};
constexpr int kExitBadArguments{2};
constexpr int kExitSkipped{77};
constexpr std::size_t kMaxArguments{8U};

/// The frame at which --preview-connect opens the dialog.
constexpr std::uint32_t kPreviewConnectFrame{2U};

constexpr int kDefaultWidth{1280};
constexpr int kDefaultHeight{800};

/// Writes one line of text to stderr.
void say(const std::string_view line) {
    const std::string text{std::string{line} + "\n"};
    std::fputs(text.c_str(), stderr);
}

void report_glfw_error(const int code, const char* const description) {
    const std::string message{fill(tr("housewerk-gui: GLFW error {0}: {1}"),
                                   {std::to_string(code), (description != nullptr) ? description : ""})};
    std::fprintf(stderr, "%s\n", message.c_str());
}

/// What the command line asked for.
struct Options final {
    std::uint32_t frames{0U};     ///< 0 = until the window is closed
    std::string screenshot;       ///< where to save the last frame, with --frames
    bool preview_plan{false};     ///< open the plan window of a dry run after the first scan, with --frames
    bool preview_connect{false};  ///< open the connect dialog, with --frames
    bool valid{true};
};

[[nodiscard]] Options parse_options(const int argc, const char* const* const argv) noexcept {
    Options options{};
    const std::size_t count{(argc > 1) ? (static_cast<std::size_t>(argc) - 1U) : 0U};
    if (count > kMaxArguments) {
        options.valid = false;
    } else {
        std::vector<std::string_view> tokens{};
        for (std::size_t index{0U}; index < count; ++index) {
            tokens.emplace_back(argv[index + 1U]);
        }
        const takt::CommandArguments arguments{takt::Span<const std::string_view>{tokens.data(), tokens.size()}};
        const takt::Result<std::uint32_t> frames{arguments.unsigned_option<std::uint32_t>("frames", 0U)};
        options.frames = frames.value_or(0U);
        const takt::Result<std::string_view> screenshot{arguments.option("screenshot")};
        if (screenshot.has_value()) {
            options.screenshot = std::string{screenshot.value()};
        }
        options.preview_plan = arguments.has_flag("preview-plan");
        options.preview_connect = arguments.has_flag("preview-connect");
        // Anything besides --frames=N [--screenshot=FILE] [--preview-plan] [--preview-connect] is a mistake: say so
        // rather than ignore it.
        const std::size_t known{(arguments.option("frames").has_value() ? 1U : 0U) +
                                (screenshot.has_value() ? 1U : 0U) + (options.preview_plan ? 1U : 0U) +
                                (options.preview_connect ? 1U : 0U)};
        const bool scripted{!options.screenshot.empty() || options.preview_plan || options.preview_connect};
        options.valid = frames.has_value() && (known == count) && (!scripted || (options.frames > 0U));
    }
    return options;
}

/// The about box's text: this program and what it was built with.
[[nodiscard]] std::string about_text() {
    std::string text{fill(tr("Housewerk {0}"), {house::core::version()})};
    text += "\n";
    text += fill(tr("Built on taktwerk {0}, Dear ImGui {1}"), {house::core::takt_version(), ImGui::GetVersion()});
    text += "\n";
    text += tr("MIT License");
    return text;
}

using house::gui::EngineChoice;
using house::gui::EngineKind;

/// Makes the engine of @p choice.
using EngineFactory = std::function<std::unique_ptr<house::gui::Backend>(const EngineChoice& choice)>;

/// The menu bar. @return false when the user asked to quit.
/// @return false when the user asked to quit; @p switching true with @p next when they chose another engine.
[[nodiscard]] bool draw_menu(bool& show_about, const house::gui::AppState& state, house::gui::EngineMenu& engines,
                             bool& switching, EngineChoice& next) {
    bool keep_running{true};
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu(tr("File").data())) {
            if (ImGui::MenuItem(tr("Quit").data(), "Ctrl+Q")) {
                keep_running = false;
            }
            ImGui::EndMenu();
        }
        switching = engines.draw_menu(state, next);
        if (ImGui::BeginMenu(tr("Help").data())) {
            if (ImGui::MenuItem(tr("About Housewerk").data())) {
                show_about = true;
            }
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Q)) {
        keep_running = false;
    }
    return keep_running;
}

void draw_about(bool& show_about) {
    const std::string popup{house::gui::with_id(tr("About Housewerk"), "about_popup")};
    if (show_about) {
        ImGui::OpenPopup(popup.c_str());
        show_about = false;
    }
    if (ImGui::BeginPopupModal(popup.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const std::string text{about_text()};
        ImGui::TextUnformatted(text.c_str());
        if (ImGui::Button(tr("Close").data())) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

/// Sets up ImGui for @p window: docking, keyboard navigation, dark style scaled to the monitor.
void set_up_imgui(GLFWwindow* const window, const float scale) {
    IMGUI_CHECKVERSION();
    static_cast<void>(ImGui::CreateContext());
    ImGuiIO& io{ImGui::GetIO()};
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    // Multi-viewport (panels as separate OS windows) stays off: it misbehaves on Wayland.
    // The layout file moves to $XDG_CONFIG_HOME/housewerk/imgui.ini with the app shell (step 41); until then none.
    io.IniFilename = nullptr;
    io.ConfigDpiScaleFonts = true;

    ImGui::StyleColorsDark();
    ImGuiStyle& style{ImGui::GetStyle()};
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;

    static_cast<void>(ImGui_ImplGlfw_InitForOpenGL(window, true));
    // OpenGL 3.0 with GLSL 1.30: the oldest the backend supports, so software rendering and old GPUs work too.
    static_cast<void>(ImGui_ImplOpenGL3_Init("#version 130"));
}

/// The status bar at the bottom: which engine acts, and its state.
void draw_status_bar(const house::gui::AppState& state) {
    // A side bar of the main viewport: it takes its height from the work area, so the dock space leaves room for it.
    ImGuiViewport* const viewport{ImGui::GetMainViewport()};
    const ImGuiWindowFlags flags{ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_MenuBar};
    if (ImGui::BeginViewportSideBar("##status", viewport, ImGuiDir_Down, ImGui::GetFrameHeight(), flags) &&
        ImGui::BeginMenuBar()) {
        std::string line{};
        if (state.engine == house::gui::EngineState::kOpening) {
            line = std::string{tr("Opening the engine...")};
        } else if (state.engine == house::gui::EngineState::kFailed) {
            line = fill(tr("The engine could not open: {0}"), {state.engine_message});
        } else {
            line = fill(state.info.root ? tr("Engine: {0} (root) on {1}") : tr("Engine: {0} on {1}"),
                        {state.info.label, state.info.host});
        }
        ImGui::TextUnformatted(line.c_str());
        ImGui::EndMenuBar();
    }
    ImGui::End();
}

/// Saves the window's last frame as a binary PPM image at @p path. @return false when it cannot be written.
[[nodiscard]] bool save_screenshot(GLFWwindow* const window, const std::string& path) {
    int width{0};
    int height{0};
    glfwGetFramebufferSize(window, &width, &height);
    if ((width <= 0) || (height <= 0)) {
        return false;
    }
    const auto columns{static_cast<std::size_t>(width)};
    const auto rows{static_cast<std::size_t>(height)};
    std::vector<unsigned char> pixels(columns * rows * 3U);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    std::FILE* const file{std::fopen(path.c_str(), "wb")};
    if (file == nullptr) {
        return false;
    }
    bool written{std::fprintf(file, "P6\n%d %d\n255\n", width, height) > 0};
    // OpenGL's first row is the bottom one.
    for (std::size_t row{rows}; written && (row > 0U); --row) {
        written = std::fwrite(&pixels[(row - 1U) * columns * 3U], 1U, columns * 3U, file) == (columns * 3U);
    }
    return (std::fclose(file) == 0) && written;
}

/// What the frame loop works with besides the window.
struct Frames final {
    std::uint32_t max_frames{0U};  ///< 0 = no limit
    std::string screenshot;
    bool preview_plan{false};
    bool preview_connect{false};
    house::gui::EngineMenu* engines{nullptr};
    EngineFactory make_engine;
    /// Set by the Settings panel's "Apply now": the frame loop restarts the engine of the same kind.
    bool* restart_requested{nullptr};
};

/// The Settings panel's "Apply now": the saved files are read when an engine opens, so unless the user chose another
/// engine, open a new one of the kind in use (the administrator's asks for the password again). A server's engine
/// reads the server's files, not the ones this window saved: it is kept.
void take_restart_request(const Frames& frames, bool& switching, EngineChoice& next) {
    if ((frames.restart_requested != nullptr) && *frames.restart_requested) {
        *frames.restart_requested = false;
        const EngineChoice& current{frames.engines->current()};
        if (!switching && (current.kind != EngineKind::kRemote)) {
            next = current;
            switching = true;
        }
    }
}

/// Draws the menu and the connect dialog, and switches to the engine the person chose (or restarts the one in use for
/// the Settings panel). @return false when the user asked to quit.
[[nodiscard]] bool draw_menu_and_switch(const Frames& frames, bool& show_about, house::gui::AppState& state,
                                        house::gui::SwitchingBackend& backend) {
    house::gui::EngineMenu& engines{*frames.engines};
    bool switching{false};
    EngineChoice next{};
    const bool running{draw_menu(show_about, state, engines, switching, next)};
    if (engines.draw_dialog(next)) {
        switching = true;
    }
    take_restart_request(frames, switching, next);
    if (switching) {
        // Another engine: what the old one showed is no longer true for this one, so start again.
        backend.replace(frames.make_engine(next));
        engines.using_engine(next);
        state = house::gui::AppState{};
        state.scan = backend.scan(house::gui::ScanRequest{});
    }
    return running;
}

/// Draws every panel in its window, docked into @p dock the first time. While @p engine is a server's, each panel but
/// the cleaner starts with a line saying it shows this computer.
void draw_panels(const std::vector<std::unique_ptr<house::gui::Panel>>& panels, const EngineChoice& engine,
                 const ImGuiID dock) {
    const bool remote{engine.kind == EngineKind::kRemote};
    const std::string note{remote ? house::gui::local_panel_note(engine.remote) : std::string{}};
    for (const std::unique_ptr<house::gui::Panel>& panel : panels) {
        // The name on the tab is translated; the identity (and so the saved layout) stays the English title.
        const std::string title{house::gui::with_id(panel->label(), panel->title())};
        // A panel seen for the first time goes into the main area; the user may move it later.
        ImGui::SetNextWindowDockID(dock, ImGuiCond_FirstUseEver);
        if (ImGui::Begin(title.c_str())) {
            if (remote && (panel->title() != house::gui::kCleanerTitle)) {
                // Only the cleaner goes through the engine: the others read this computer, whatever it is.
                ImGui::TextWrapped("%s", note.c_str());
                ImGui::Separator();
            }
            panel->draw();
        }
        ImGui::End();
    }
}

/// Runs frames until the window closes, the user quits or @p max_frames (0 = no limit) are drawn.
void run_frames(GLFWwindow* const window, const Frames& frames, std::vector<std::unique_ptr<house::gui::Panel>>& panels,
                house::gui::AppState& state, house::gui::SwitchingBackend& backend) {
    const std::uint32_t max_frames{frames.max_frames};
    const std::string& screenshot{frames.screenshot};
    bool running{true};
    bool show_about{false};
    bool previewed{false};
    house::gui::EngineMenu& engines{*frames.engines};
    std::uint32_t frame{0U};
    // The event loop has no bound of its own: it ends when the window closes (or after --frames).
    while (running && (glfwWindowShouldClose(window) == GLFW_FALSE) && ((max_frames == 0U) || (frame < max_frames))) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // The backend's events of this frame: never waits.
        for (const house::gui::Event& event : backend.poll()) {
            state.apply(event);
        }
        engines.update(state);
        if (frames.preview_connect && (frame == kPreviewConnectFrame)) {
            engines.open_dialog();  // after the first frames, whose focus on the cleaner would close it
        }
        if (frames.preview_plan && !previewed && (state.engine == house::gui::EngineState::kReady) &&
            (state.scan == 0U) && !state.rows.empty()) {
            house::gui::PlanRequest request{};
            request.item_ids = state.ticked_ids();
            request.dry_run = true;
            state.planning = backend.plan(std::move(request));
            previewed = true;
        }
        running = draw_menu_and_switch(frames, show_about, state, backend);
        draw_status_bar(state);
        const ImGuiID dock{ImGui::DockSpaceOverViewport(0U, nullptr, ImGuiDockNodeFlags_None)};
        draw_about(show_about);
        draw_panels(panels, engines.current(), dock);
        if ((frame == 1U) && !panels.empty()) {
            // Docked together, the panel registered last would be the tab shown: start with the first, the cleaner.
            const std::string first{house::gui::with_id(panels.front()->label(), panels.front()->title())};
            ImGui::SetWindowFocus(first.c_str());
        }

        ImGui::Render();
        int width{0};
        int height{0};
        glfwGetFramebufferSize(window, &width, &height);
        glViewport(0, 0, width, height);
        glClearColor(0.1F, 0.1F, 0.1F, 1.0F);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        ++frame;
        if (!screenshot.empty() && (frame == max_frames) && !save_screenshot(window, screenshot)) {
            say(tr("housewerk-gui: the screenshot could not be written"));
        }
        glfwSwapBuffers(window);
    }
}

}  // namespace

int main(const int argc, const char* const* const argv) {
    const Options options{parse_options(argc, argv)};
    if (!options.valid) {
        say(tr("usage: housewerk-gui [--frames=N [--screenshot=FILE] [--preview-plan] [--preview-connect]]"));
        return kExitBadArguments;
    }
    const int no_display_exit{(options.frames > 0U) ? kExitSkipped : kExitFailure};
    // An engine process that ended must not end the window when the next request is written to it.
    house::platform::ignore_broken_pipes();

    static_cast<void>(glfwSetErrorCallback(report_glfw_error));
    if (glfwInit() == GLFW_FALSE) {
        say(tr("housewerk-gui: cannot open a display; on a server, use `housewerk` in the terminal"));
        return no_display_exit;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    float scale{ImGui_ImplGlfw_GetContentScaleForMonitor(glfwGetPrimaryMonitor())};
    if (scale <= 0.0F) {
        scale = 1.0F;
    }
    GLFWwindow* const window{glfwCreateWindow(static_cast<int>(static_cast<float>(kDefaultWidth) * scale),
                                              static_cast<int>(static_cast<float>(kDefaultHeight) * scale), "Housewerk",
                                              nullptr, nullptr)};
    if (window == nullptr) {
        say(tr("housewerk-gui: cannot create an OpenGL 3.0 window"));
        glfwTerminate();
        return no_display_exit;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    set_up_imgui(window, scale);

    // The engine, on its own thread: the window's thread never touches a file.
    const house::Expected<std::string> self{house::platform::self_executable()};
    const std::string program{self.has_value() ? self.value() : std::string{}};
    // The server is `housewerk`, installed next to the window.
    const std::string server{program.empty() ? std::string{}
                                             : (program.substr(0U, program.rfind('/') + 1U) + "housewerk")};
    Frames frames{};
    frames.max_frames = options.frames;
    frames.screenshot = options.screenshot;
    frames.preview_plan = options.preview_plan;
    const bool can_elevate{(::geteuid() != 0U) && !server.empty() && (::access(server.c_str(), X_OK) == 0) &&
                           (::access("/usr/bin/pkexec", X_OK) == 0)};
    const bool can_ssh{::access(house::gui::kSshProgram, X_OK) == 0};
    // The servers' list is read and written on a thread of its own; a scripted run (--frames) keeps none, so a test
    // never touches the person's files.
    house::gui::EngineMenu engines{
        can_elevate, can_ssh,
        (options.frames == 0U) ? std::make_unique<house::gui::RecentHostsFile>(house::gui::locate_user_hosts_file)
                               : std::unique_ptr<house::gui::RecentHostsFile>{}};
    frames.engines = &engines;
    frames.preview_connect = options.preview_connect;
    // `housewerk` is also the per-user worker an engine running as root starts (`housewerk worker --stdio`).
    frames.make_engine = [server](const EngineChoice& choice) -> std::unique_ptr<house::gui::Backend> {
        if (choice.kind == EngineKind::kRoot) {
            return std::make_unique<house::gui::ProcessBackend>(house::gui::pkexec_command(server));
        }
        if (choice.kind == EngineKind::kRemote) {
            return std::make_unique<house::gui::ProcessBackend>(house::gui::ssh_command(choice.remote));
        }
        return std::make_unique<house::gui::InProcessBackend>(
            [](std::string& error) {
                std::vector<house::core::LoadIssue> issues{};
                return house::server::open_engine(house::core::SessionOptions{}, issues, error);
            },
            server);
    };
    house::gui::SwitchingBackend backend{frames.make_engine(EngineChoice{})};
    house::gui::AppState state{};
    state.scan = backend.scan(house::gui::ScanRequest{});

    bool restart_requested{false};
    frames.restart_requested = &restart_requested;
    std::vector<std::unique_ptr<house::gui::Panel>> panels{};
    panels.push_back(house::gui::make_cleaner_panel(state, backend));
    panels.push_back(house::gui::make_settings_panel(state, [&restart_requested]() { restart_requested = true; }));
    house::gui::GuiContext context{panels, [](std::string& error) {
                                       std::vector<house::core::LoadIssue> issues{};
                                       return house::server::open_engine(house::core::SessionOptions{}, issues, error);
                                   }};
    // A panel that cannot be registered is a bug in this program.
    const takt::Status registered{house::gui::register_feature_panels(context)};
    TAKT_ASSERT(takt::is_ok(registered));

    run_frames(window, frames, panels, state, backend);

    panels.clear();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return kExitOk;
}
