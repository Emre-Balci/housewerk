#include "catalog/projects.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "core/clock.hpp"
#include "core/model/item_builder.hpp"
#include "platform/fs_list.hpp"
#include "platform/paths.hpp"

namespace house::catalog {

namespace {

constexpr std::int64_t kSecondsPerDay{86400};
/// The most entries read from inside a build folder when looking for its marker file.
constexpr std::size_t kMaxMarkerEntries{10000U};
constexpr std::array<std::string_view, 9U> kRootNames{"src",  "source", "projects",     "Projects", "dev",
                                                      "code", "repos",  "Repositories", "go/src"};

/// What sits beside a build folder, from the files of the project folder it is in.
struct Neighbours final {
    bool cargo{false};
    bool maven{false};
    bool gradle{false};
    bool csproj{false};
};

/// A folder still to be listed.
struct Pending final {
    std::string path;
    std::uint32_t depth{0U};  ///< levels below the root: a project folder is 1
};

/// The state of one search.
struct Search final {
    const ProjectScanLimits* limits{nullptr};
    std::vector<std::string> found;
    std::vector<Pending> stack;
    std::size_t listed{0U};
};

[[nodiscard]] bool starts_with(const std::string_view text, const std::string_view prefix) noexcept {
    return text.substr(0U, prefix.size()) == prefix;
}

[[nodiscard]] bool ends_with(const std::string_view text, const std::string_view suffix) noexcept {
    return (text.size() >= suffix.size()) && (text.substr(text.size() - suffix.size()) == suffix);
}

/// @return false for a path a pattern would read as wildcards or variables: it could not be named safely.
[[nodiscard]] bool plain_path(const std::string_view path) noexcept {
    return !platform::has_wildcard(path) && (path.find('$') == std::string_view::npos) &&
           (path.find('\\') == std::string_view::npos);
}

/// @return true when the folder @p path holds a regular file called @p name.
[[nodiscard]] bool holds_file(const std::string& path, const std::string_view name) {
    std::vector<platform::FolderEntry> entries{};
    const takt::Status status{platform::list_folder(path, kMaxMarkerEntries, entries)};
    bool found{false};
    if (takt::is_ok(status) || (status == takt::Status::kResourceLimit)) {
        for (const platform::FolderEntry& entry : entries) {
            if ((entry.kind == platform::EntryKind::kFile) && (entry.name == name)) {
                found = true;
                break;
            }
        }
    }
    return found;
}

[[nodiscard]] Neighbours neighbours_of(const std::vector<platform::FolderEntry>& entries) {
    Neighbours neighbours{};
    for (const platform::FolderEntry& entry : entries) {
        if (entry.kind != platform::EntryKind::kFile) {
            continue;
        }
        neighbours.cargo = neighbours.cargo || (entry.name == "Cargo.toml");
        neighbours.maven = neighbours.maven || (entry.name == "pom.xml");
        neighbours.gradle = neighbours.gradle || (entry.name == "build.gradle") || (entry.name == "build.gradle.kts");
        neighbours.csproj = neighbours.csproj || ends_with(entry.name, ".csproj");
    }
    return neighbours;
}

/// @return true when the folder @p name at @p path, beside @p neighbours, is build output of a project.
[[nodiscard]] bool is_build_output(const std::string& path, const std::string_view name, const Neighbours& neighbours) {
    bool output{false};
    if ((name == "node_modules") || (name == "__pycache__")) {
        output = true;
    } else if (name == "target") {
        output = neighbours.cargo || neighbours.maven;
    } else if (name == ".gradle") {
        output = neighbours.gradle;
    } else if ((name == ".venv") || (name == "venv")) {
        output = holds_file(path, "pyvenv.cfg");
    } else if ((name == "bin") || (name == "obj")) {
        output = neighbours.csproj;
    } else if (name == "build") {
        output = neighbours.gradle || holds_file(path, "CMakeCache.txt");
    } else if (starts_with(name, "cmake-build-")) {
        output = holds_file(path, "CMakeCache.txt");
    } else {
        // Anything else is not build output.
    }
    return output;
}

/// Takes the build folders among the entries of the folder @p path (at @p depth) into the search, and stacks the
/// folders to look into.
void inspect(Search& search, const std::string& path, const std::uint32_t depth,
             const std::vector<platform::FolderEntry>& entries) {
    const Neighbours neighbours{neighbours_of(entries)};
    for (const platform::FolderEntry& entry : entries) {
        if (entry.kind != platform::EntryKind::kFolder) {
            continue;
        }
        const std::string child{platform::join_path(path, entry.name)};
        if (is_build_output(child, entry.name, neighbours)) {
            if ((search.found.size() < search.limits->max_found) && plain_path(child)) {
                search.found.push_back(child);
            }
        } else if (((depth + 1U) < search.limits->max_depth) && !entry.name.empty() && (entry.name.front() != '.')) {
            search.stack.push_back(Pending{child, depth + 1U});
        } else {
            // Too deep, or hidden (.git...): not entered.
        }
    }
}

/// @return the newest modification time among @p folder_mtime and the entries.
[[nodiscard]] std::int64_t newest_of(const std::int64_t folder_mtime,
                                     const std::vector<platform::FolderEntry>& entries) {
    std::int64_t newest{folder_mtime};
    for (const platform::FolderEntry& entry : entries) {
        newest = std::max(newest, entry.mtime);
    }
    return newest;
}

[[nodiscard]] bool listed_ok(const takt::Status status) noexcept {
    return takt::is_ok(status) || (status == takt::Status::kResourceLimit);
}

}  // namespace

std::vector<std::string> default_project_roots(const std::string_view home) {
    std::vector<std::string> roots{};
    for (const std::string_view name : kRootNames) {
        std::string root{home};
        root += '/';
        root += name;
        roots.push_back(std::move(root));
    }
    return roots;
}

std::vector<std::string> find_stale_build_output(const std::vector<std::string>& roots, const std::int64_t now_unix,
                                                 const std::uint32_t stale_days, const ProjectScanLimits& limits) {
    Search search{};
    search.limits = &limits;
    const std::int64_t stale_before{now_unix - (static_cast<std::int64_t>(stale_days) * kSecondsPerDay)};
    for (const std::string& root : roots) {
        std::vector<platform::FolderEntry> projects{};
        if (!listed_ok(platform::list_folder(root, limits.max_entries, projects))) {
            continue;
        }
        for (const platform::FolderEntry& project : projects) {
            if ((search.listed >= limits.max_folders) || (project.kind != platform::EntryKind::kFolder) ||
                project.name.empty() || (project.name.front() == '.')) {
                continue;
            }
            const std::string project_path{platform::join_path(root, project.name)};
            std::vector<platform::FolderEntry> top{};
            ++search.listed;
            if (!listed_ok(platform::list_folder(project_path, limits.max_entries, top)) ||
                (newest_of(project.mtime, top) > stale_before)) {
                continue;  // unreadable, or changed lately: a project in use
            }
            inspect(search, project_path, 1U, top);
            // Each pass lists one folder of this project; the total number of folders is bounded.
            for (; !search.stack.empty() && (search.listed < limits.max_folders);) {
                const Pending next{std::move(search.stack.back())};
                search.stack.pop_back();
                std::vector<platform::FolderEntry> entries{};
                ++search.listed;
                if (listed_ok(platform::list_folder(next.path, limits.max_entries, entries))) {
                    inspect(search, next.path, next.depth, entries);
                }
            }
            search.stack.clear();
        }
    }
    std::sort(search.found.begin(), search.found.end());
    return search.found;
}

void StaleProjectsProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    for (const core::TargetUser& user : context.users) {
        const std::vector<std::string> found{
            find_stale_build_output(default_project_roots(user.environment.home), core::wall_now(), kStaleProjectDays)};
        if (found.empty()) {
            continue;
        }
        core::ItemOwner owner{};
        owner.user = user.account.name;
        owner.uid = user.account.uid;
        owner.gid = user.account.gid;
        owner.home = user.environment.home;
        core::ItemBuilder builder{"dev.stale-projects", "Stale projects: build output and environments",
                                  core::Group::kDeveloper};
        builder
            .description(
                "Build output and environments in projects (folders directly in ~/src, ~/source, ~/projects, "
                "~/Projects, ~/dev, ~/code, ~/repos, ~/Repositories or ~/go/src) whose files and folders "
                "have not changed for 30 days: node_modules, `target` folders of Rust and Maven projects, "
                "Python virtual environments (.venv, venv) and __pycache__, .NET bin and obj, CMake build "
                "folders, Gradle's .gradle and build. Your own files are not touched. Each comes back when "
                "you build or install the project again, which takes time and, for node_modules and "
                "virtual environments, a download: check that a project can still be set up (a lock "
                "file, network access) before you remove its environment. Only the top level of a project "
                "is looked at to judge whether it is in use.")
            .tag("projects")
            .action("delete")
            .probe("size")
            .checked_by_default(false);
        for (const std::string& folder : found) {
            builder.path(folder);
        }
        sink.add(builder.owned_by(std::move(owner)).take());
    }
}

}  // namespace house::catalog
