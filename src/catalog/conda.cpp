#include "catalog/conda.hpp"

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "core/model/item_builder.hpp"
#include "platform/expected.hpp"
#include "platform/glob.hpp"
#include "platform/paths.hpp"

namespace house::catalog {

namespace {

struct Install final {
    std::string_view id_part;
    std::string_view name;
    std::string_view folder;  ///< relative to the home
};

constexpr std::array<Install, 4U> kHomeInstalls{{
    {"miniconda3", "Miniconda", "miniconda3"},
    {"anaconda3", "Anaconda", "anaconda3"},
    {"miniforge3", "Miniforge", "miniforge3"},
    {"mambaforge", "Mambaforge", "mambaforge"},
}};

[[nodiscard]] bool exists(const std::string& path) {
    const Expected<std::vector<std::string>> found{platform::expand_glob(path)};
    return found.has_value() && !found.value().empty();
}

/// @return the item of the conda at @p program (an absolute path), as a builder still to be given an owner or scope.
[[nodiscard]] core::ItemBuilder conda_item(const std::string& id, const std::string& name, const std::string& program) {
    core::ItemBuilder builder{id, name + ": unused packages and caches", core::Group::kDeveloper};
    builder
        .description(
            "What `conda clean --all` removes from this conda install: downloaded package archives, "
            "extracted packages no environment uses, and the index cache (and its temporary files and "
            "logs). Environments and the packages they use are kept. The size is what conda's dry run "
            "reports for archives and unused packages; the other parts are small. Packages are linked "
            "into environments, so the freed space can differ a little. Creating or updating an "
            "environment downloads again what it needs.")
        .tag("conda")
        .tag("python")
        .action("run")
        .action_list("command", {program, "clean", "--all", "--yes"})
        .action_parameter("description", "conda removes unused packages and caches")
        .probe("command-json")
        .probe_list("command", {program, "clean", "--all", "--dry-run", "--json"})
        .probe_list("keys", {"tarballs.total_size", "packages.total_size"})
        .guard_process("conda")
        .guard_process("mamba")
        .checked_by_default(false);
    return builder;
}

}  // namespace

void CondaProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    for (const core::TargetUser& user : context.users) {
        for (const Install& install : kHomeInstalls) {
            std::string root{user.environment.home};
            root += '/';
            root += install.folder;
            const std::string program{platform::join_path(platform::join_path(root, "bin"), "conda")};
            if (!exists(program)) {
                continue;
            }
            core::ItemOwner owner{};
            owner.user = user.account.name;
            owner.uid = user.account.uid;
            owner.gid = user.account.gid;
            owner.home = user.environment.home;
            core::ItemBuilder builder{
                conda_item("dev.conda." + std::string{install.id_part}, std::string{install.name}, program)};
            sink.add(builder.owned_by(std::move(owner)).take());
        }
    }
    const std::string system_program{"/opt/conda/bin/conda"};
    if (exists(system_program)) {
        core::ItemBuilder builder{conda_item("dev.conda.opt", "Conda in /opt/conda", system_program)};
        sink.add(builder.system_scope().take());
    }
}

}  // namespace house::catalog
