/// @file projects.hpp
/// @brief Build output and environments of projects nobody has touched for a while: node_modules, Rust and Maven
///        `target`, virtual environments, `__pycache__`, .NET `bin`/`obj`, CMake and Gradle build folders.

#ifndef HOUSE_CATALOG_PROJECTS_HPP
#define HOUSE_CATALOG_PROJECTS_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/registry/handlers.hpp"

namespace house::catalog {

/// The bounds of the search, against a huge or cyclic-looking tree.
struct ProjectScanLimits final {
    std::uint32_t max_depth{4U};       ///< levels below a root at which build output is looked for
    std::size_t max_folders{20000U};   ///< folders listed in all
    std::size_t max_found{2000U};      ///< build folders found in all
    std::size_t max_entries{100000U};  ///< entries read from one folder
};

/// The days without change after which a project counts as stale.
inline constexpr std::uint32_t kStaleProjectDays{30U};

/// The project roots looked at by default: ~/src, ~/source, ~/projects, ~/Projects, ~/dev, ~/code, ~/repos,
/// ~/Repositories and ~/go/src (the ones that exist are searched).
[[nodiscard]] std::vector<std::string> default_project_roots(std::string_view home);

/// Looks in each project (a folder directly in one of @p roots) that has not changed for @p stale_days (the newest
/// modification time among the project folder and the entries at its top level is older than that, by @p now_unix)
/// for build output, at most limits.max_depth levels below the root: `node_modules`; `target` beside a Cargo.toml or
/// pom.xml; `.venv` or `venv` holding a pyvenv.cfg; `__pycache__`; `bin` and `obj` beside a *.csproj; `build` or
/// `cmake-build-*` holding a CMakeCache.txt; `.gradle` and `build` beside a build.gradle(.kts). Hidden folders are
/// not entered and neither is anything found; symbolic links are never followed. Paths that a pattern would read
/// as wildcards or variables are left out.
/// @return the folders found, in the order of the search.
[[nodiscard]] std::vector<std::string> find_stale_build_output(const std::vector<std::string>& roots,
                                                               std::int64_t now_unix, std::uint32_t stale_days,
                                                               const ProjectScanLimits& limits = {});

/// For each target user: one item with the build output of the stale projects found under the default roots. (The
/// settings' project folders are not read: providers are given no settings.) Nothing is added when none is found.
class StaleProjectsProvider final : public core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "stale-projects";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;
};

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_PROJECTS_HPP
