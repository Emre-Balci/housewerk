#include "catalog/packages.hpp"

#include <array>
#include <chrono>
#include <utility>

#include "catalog/tagged_caches.hpp"
#include "core/model/item_builder.hpp"
#include "platform/expected.hpp"
#include "platform/glob.hpp"
#include "platform/paths.hpp"

namespace house::catalog {

namespace {

constexpr std::chrono::seconds kAskTimeout{60};
constexpr std::size_t kMaxAnswer{std::size_t{8U} << 20U};
/// Removing packages must not be cut short.
constexpr std::string_view kRemovalTimeout{"3600"};

/// @return the fields of @p line separated by blanks.
[[nodiscard]] std::vector<std::string_view> fields_of(std::string_view line) {
    std::vector<std::string_view> fields{};
    // Each pass takes one field and the blanks before it.
    while (!line.empty()) {
        const std::size_t start{line.find_first_not_of(" \t")};
        if (start == std::string_view::npos) {
            break;
        }
        line.remove_prefix(start);
        const std::size_t end{line.find_first_of(" \t")};
        fields.push_back(line.substr(0U, end));
        line.remove_prefix((end == std::string_view::npos) ? line.size() : end);
    }
    return fields;
}

[[nodiscard]] bool has_note(const std::string_view notes, const std::string_view note) {
    bool found{false};
    std::string_view rest{notes};
    // Each pass takes one comma-separated note.
    while (!rest.empty() && !found) {
        const std::size_t comma{rest.find(',')};
        found = rest.substr(0U, comma) == note;
        rest.remove_prefix((comma == std::string_view::npos) ? rest.size() : (comma + 1U));
    }
    return found;
}

[[nodiscard]] bool starts_with(const std::string& text, const std::string_view prefix) noexcept {
    return text.compare(0U, prefix.size(), prefix) == 0;
}

/// @return the lines of @p output.
[[nodiscard]] std::vector<std::string_view> lines_of(std::string_view output) {
    std::vector<std::string_view> lines{};
    while (!output.empty()) {
        const std::size_t end{output.find('\n')};
        lines.push_back(output.substr(0U, end));
        output.remove_prefix((end == std::string_view::npos) ? output.size() : (end + 1U));
    }
    return lines;
}

}  // namespace

std::string ask_program(const std::vector<std::string>& arguments, const std::string& search_path) {
    std::string output{};
    Expected<std::string> program{platform::find_program(arguments.front(), search_path)};
    if (program.has_value()) {
        platform::SpawnOptions spawn{};
        spawn.arguments = arguments;
        spawn.arguments.front() = program.take();
        spawn.environment =
            platform::sanitized_environment(platform::process_variables(), std::vector<std::string>{"HOME", "USER"});
        spawn.timeout = kAskTimeout;
        spawn.max_output = kMaxAnswer;
        platform::SpawnResult result{};
        if (takt::is_ok(platform::run_program(spawn, result)) && result.succeeded()) {
            output = std::move(result.output);
        }
    }
    return output;
}

std::vector<SnapEntry> parse_snap_list(const std::string_view output) {
    std::vector<SnapEntry> snaps{};
    constexpr std::size_t kNotesField{5U};
    bool header{true};
    for (const std::string_view line : lines_of(output)) {
        const std::vector<std::string_view> fields{fields_of(line)};
        if (header) {
            header = false;  // "Name Version Rev Tracking Publisher Notes"
            continue;
        }
        if (fields.size() < 3U) {
            continue;
        }
        SnapEntry snap{};
        snap.name = std::string{fields[0]};
        snap.revision = std::string{fields[2]};
        const std::string_view notes{(fields.size() > kNotesField) ? fields[kNotesField] : std::string_view{}};
        snap.disabled = has_note(notes, "disabled");
        snap.base = has_note(notes, "base") || has_note(notes, "snapd") || has_note(notes, "core");
        snaps.push_back(std::move(snap));
    }
    return snaps;
}

bool is_shared_snap(const SnapEntry& snap) noexcept {
    return snap.base || (snap.name == "snapd") || starts_with(snap.name, "core") || starts_with(snap.name, "gnome-") ||
           (snap.name == "gtk-common-themes") || starts_with(snap.name, "kde-frameworks-") ||
           starts_with(snap.name, "mesa-") || (snap.name == "bare");
}

std::vector<FlatpakApp> parse_flatpak_list(const std::string_view output) {
    std::vector<FlatpakApp> apps{};
    for (const std::string_view line : lines_of(output)) {
        const std::vector<std::string_view> fields{fields_of(line)};
        if (fields.size() < 2U) {
            continue;
        }
        FlatpakApp app{};
        app.id = std::string{fields[0]};
        app.system = fields[1] != "user";
        apps.push_back(std::move(app));
    }
    return apps;
}

void SnapProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    static_cast<void>(context);
    const std::string output{ask_program({"snap", "list", "--all"}, search_path_)};
    for (const SnapEntry& snap : parse_snap_list(output)) {
        const std::string part{id_part_of(snap.name)};
        if (part.empty() || platform::has_wildcard(snap.name) || platform::has_wildcard(snap.revision)) {
            continue;
        }
        if (snap.disabled) {
            sink.add(core::ItemBuilder{"system.snap.revision." + part + "." + id_part_of(snap.revision),
                                       "Old revision of the snap " + snap.name + " (" + snap.revision + ")",
                                       core::Group::kSystem}
                         .description("A revision snapd keeps after an update so it can go back to it. The "
                                      "current revision stays; going back is no longer possible after removing it.")
                         .tag("snap")
                         .action("run")
                         .action_list("command", {"snap", "remove", snap.name, "--revision=" + snap.revision})
                         .action_parameter("interruptible", "false")
                         .action_parameter("timeout", std::string{kRemovalTimeout})
                         .probe("size")
                         .path("/var/lib/snapd/snaps/" + snap.name + "_" + snap.revision + ".snap")
                         .checked_by_default(true)
                         .take());
        } else if (!is_shared_snap(snap)) {
            sink.add(core::ItemBuilder{"packages.snap." + part, "Snap: " + snap.name, core::Group::kPackages}
                         .description("The program " + snap.name +
                                      " installed as a snap, with its data in "
                                      "~/snap/" +
                                      snap.name +
                                      " of every user (snapd keeps a snapshot of that data "
                                      "for a while). Install it again to get it back.")
                         .tag("snap")
                         .system_scope()
                         .action("run")
                         .action_list("command", {"snap", "remove", snap.name})
                         .action_parameter("interruptible", "false")
                         .action_parameter("timeout", std::string{kRemovalTimeout})
                         .probe("size")
                         .path("/var/lib/snapd/snaps/" + snap.name + "_*.snap")
                         .guard_process(snap.name)
                         .take());
        } else {
            // Needed by other snaps: not offered.
        }
    }
}

void FlatpakProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    const std::string output{
        ask_program({"flatpak", "list", "--app", "--columns=application,installation"}, search_path_)};
    const bool root{context.identity.is_root()};
    for (const FlatpakApp& app : parse_flatpak_list(output)) {
        const std::string part{id_part_of(app.id)};
        if (part.empty() || platform::has_wildcard(app.id) || (!app.system && (root || context.users.empty()))) {
            continue;
        }
        core::ItemBuilder builder{"packages.flatpak." + part, "Flatpak: " + app.id, core::Group::kPackages};
        builder
            .description("The app " + app.id + " installed with Flatpak. Its data in ~/.var/app/" + app.id +
                         " is kept; install it again to get the app back.")
            .tag("flatpak")
            .action("run")
            .action_list("command", {"flatpak", "uninstall", "--assumeyes", "--noninteractive",
                                     app.system ? "--system" : "--user", app.id})
            .action_parameter("interruptible", "false")
            .action_parameter("timeout", std::string{kRemovalTimeout})
            .probe("size");
        if (app.system) {
            builder.system_scope().path("/var/lib/flatpak/app/" + app.id);
            sink.add(builder.take());
        } else {
            const core::TargetUser& user{context.users.front()};
            core::ItemOwner owner{};
            owner.user = user.account.name;
            owner.uid = user.account.uid;
            owner.gid = user.account.gid;
            owner.home = user.environment.home;
            builder.path("${XDG_DATA_HOME}/flatpak/app/" + app.id);
            sink.add(builder.owned_by(std::move(owner)).take());
        }
    }
}

void AppImageProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    constexpr std::array<std::string_view, 3U> kFolders{"Applications", "AppImages", ".local/bin"};
    for (const core::TargetUser& user : context.users) {
        for (const std::string_view folder : kFolders) {
            const std::string base{platform::join_path(user.environment.home, folder)};
            for (const char* const pattern : {"/*.AppImage", "/*.appimage"}) {
                const Expected<std::vector<std::string>> found{platform::expand_glob(base + pattern)};
                if (!found.has_value()) {
                    continue;
                }
                for (const std::string& path : found.value()) {
                    const std::string name{platform::name_of(path)};
                    const std::string part{id_part_of(name.substr(0U, name.rfind('.')))};
                    if (part.empty() || platform::has_wildcard(name)) {
                        continue;
                    }
                    core::ItemOwner owner{};
                    owner.user = user.account.name;
                    owner.uid = user.account.uid;
                    owner.gid = user.account.gid;
                    owner.home = user.environment.home;
                    sink.add(core::ItemBuilder{"packages.appimage." + part, "AppImage: " + name, core::Group::kPackages}
                                 .description("The program " + name + ", kept as one AppImage file in " +
                                              std::string{folder} +
                                              ". Its settings in your home stay; download it "
                                              "again to get it back.")
                                 .tag("appimage")
                                 .action("delete")
                                 .probe("size")
                                 .path(path)
                                 .guard_process(name)
                                 .owned_by(std::move(owner))
                                 .take());
                }
            }
        }
    }
}

}  // namespace house::catalog
