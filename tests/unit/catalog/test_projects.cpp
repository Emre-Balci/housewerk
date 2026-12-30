// Stale project build output and conda installs, over fixture homes in temporary folders.

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "catalog/conda.hpp"
#include "catalog/projects.hpp"
#include "core/clock.hpp"
#include "core/registry/registry.hpp"
#include "platform/environment.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

constexpr std::int64_t kDay{86400};

[[nodiscard]] std::string under(const std::string& base, const std::string& name) {
    std::string path{base};
    path += '/';
    path += name;
    return path;
}

[[nodiscard]] bool make_folders(const std::string& base, const std::vector<std::string>& folders) {
    bool ok{true};
    for (const std::string& folder : folders) {
        ok = ok && (::mkdir(under(base, folder).c_str(), 0700) == 0);
    }
    return ok;
}

[[nodiscard]] bool make_files(const std::string& base, const std::vector<std::string>& files) {
    bool ok{true};
    for (const std::string& file : files) {
        std::FILE* const stream{std::fopen(under(base, file).c_str(), "w")};
        ok = ok && (stream != nullptr);
        if (stream != nullptr) {
            ok = (std::fclose(stream) == 0) && ok;
        }
    }
    return ok;
}

/// Sets the modification time of each of @p names in @p base to @p when (links as links).
[[nodiscard]] bool set_times(const std::string& base, const std::vector<std::string>& names, const std::int64_t when) {
    bool ok{true};
    for (const std::string& name : names) {
        std::array<struct timespec, 2U> times{};
        times[0].tv_sec = static_cast<time_t>(when);
        times[1].tv_sec = static_cast<time_t>(when);
        ok = ok && (::utimensat(AT_FDCWD, under(base, name).c_str(), times.data(), AT_SYMLINK_NOFOLLOW) == 0);
    }
    return ok;
}

[[nodiscard]] house::core::CatalogContext context_for(const std::string& home) {
    house::core::CatalogContext context{};
    house::core::TargetUser user{};
    user.account.name = "ana";
    user.account.uid = 1000U;
    house::Expected<house::platform::UserEnvironment> environment{
        house::platform::make_user_environment("ana", home, house::platform::Variables{}, "")};
    CHECK(environment.has_value());
    user.environment = environment.take();
    context.users.push_back(user);
    return context;
}

/// Builds home/src with a stale project (build output of every kind, and look-alikes that are not) and a fresh one.
/// @return true when everything was made.
[[nodiscard]] bool make_projects(const std::string& home, const std::int64_t old_time) {
    const std::string src{home + "/src"};
    const std::string stale{src + "/old"};
    bool ok{make_folders(home, {"src", "src/old", "src/fresh"})};
    ok = ok && make_folders(stale, {"target",
                                    "node_modules",
                                    "node_modules/x",
                                    "node_modules/x/node_modules",
                                    ".venv",
                                    "venv",
                                    "pkg",
                                    "pkg/__pycache__",
                                    "a",
                                    "a/b",
                                    "a/b/node_modules",
                                    "a/b/c",
                                    "a/b/c/node_modules",
                                    "dotnet",
                                    "dotnet/bin",
                                    "dotnet/obj",
                                    "cm",
                                    "cm/build",
                                    "cm/cmake-build-debug",
                                    "cm2",
                                    "cm2/build",
                                    "cm2/cmake-build-x",
                                    "gr",
                                    "gr/.gradle",
                                    "gr/build",
                                    "gr2",
                                    "gr2/.gradle",
                                    "tgt",
                                    "tgt/target",
                                    "we*ird",
                                    "we*ird/node_modules"});
    ok = ok && make_files(stale, {"Cargo.toml", ".venv/pyvenv.cfg", "dotnet/x.csproj", "cm/build/CMakeCache.txt",
                                  "cm/cmake-build-debug/CMakeCache.txt", "gr/build.gradle"});
    ok = ok && (::symlink(stale.c_str(), (src + "/link").c_str()) == 0);
    ok = ok && make_folders(src + "/fresh", {"node_modules"});
    ok = ok && set_times(stale,
                         {"Cargo.toml", "target", "node_modules", ".venv", "venv", "pkg", "a", "dotnet", "cm", "cm2",
                          "gr", "gr2", "tgt", "we*ird"},
                         old_time);
    ok = ok && set_times(src, {"old"}, old_time);
    return ok;
}

}  // namespace

TEST_CASE(stale_projects_give_their_build_output) {
    const test::TempDirectory folder{};
    const std::string& home{folder.path()};
    const std::int64_t now{house::core::wall_now()};
    REQUIRE(make_projects(home, now - (40 * kDay)));
    const std::string old{home + "/src/old"};

    const std::vector<std::string> found{house::catalog::find_stale_build_output(
        {home + "/nothing", home + "/src"}, now, house::catalog::kStaleProjectDays)};
    const std::vector<std::string> expected{
        old + "/.venv",        old + "/a/b/node_modules", old + "/cm/build",   old + "/cm/cmake-build-debug",
        old + "/dotnet/bin",   old + "/dotnet/obj",       old + "/gr/.gradle", old + "/gr/build",
        old + "/node_modules", old + "/pkg/__pycache__",  old + "/target"};
    CHECK(found == expected);
    // A project changed lately is left alone; a longer limit leaves the old one alone too.
    CHECK(house::catalog::find_stale_build_output({home + "/src"}, now - (60 * kDay), 30U).empty());
}

TEST_CASE(project_search_is_bounded) {
    const test::TempDirectory folder{};
    const std::string& home{folder.path()};
    const std::int64_t now{house::core::wall_now()};
    REQUIRE(make_projects(home, now - (40 * kDay)));
    house::catalog::ProjectScanLimits limits{};
    limits.max_found = 3U;
    CHECK(house::catalog::find_stale_build_output({home + "/src"}, now, 30U, limits).size() == 3U);
    limits = house::catalog::ProjectScanLimits{};
    limits.max_depth = 2U;  // targets directly in a project only
    const std::vector<std::string> shallow{house::catalog::find_stale_build_output({home + "/src"}, now, 30U, limits)};
    CHECK(shallow == (std::vector<std::string>{home + "/src/old/.venv", home + "/src/old/node_modules",
                                               home + "/src/old/target"}));
    limits = house::catalog::ProjectScanLimits{};
    // One folder listed in all: at most the top level of the first project listed (which one depends on the order
    // the file system gives).
    limits.max_folders = 1U;
    CHECK(house::catalog::find_stale_build_output({home + "/src"}, now, 30U, limits).size() <= 3U);
}

TEST_CASE(stale_projects_provider_makes_one_item_per_user) {
    const test::TempDirectory folder{};
    const std::string& home{folder.path()};
    REQUIRE(make_projects(home, house::core::wall_now() - (40 * kDay)));
    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::StaleProjectsProvider>()) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<house::core::Item> items{house::core::provide_items(providers, context_for(home), issues)};
    REQUIRE(items.size() == 1U);
    CHECK(items[0].id == "dev.stale-projects@ana");
    CHECK(items[0].group == house::core::Group::kDeveloper);
    CHECK(items[0].action.id == "delete");
    CHECK(!items[0].checked_by_default);
    CHECK(items[0].paths.size() == 11U);
    CHECK(issues.empty());

    const test::TempDirectory empty{};
    CHECK(house::core::provide_items(providers, context_for(empty.path()), issues).empty());
    CHECK(house::catalog::default_project_roots("/home/ana").size() == 9U);
    CHECK(house::catalog::default_project_roots("/home/ana").back() == "/home/ana/go/src");
}

TEST_CASE(conda_installs_become_items) {
    const test::TempDirectory folder{};
    const std::string& home{folder.path()};
    REQUIRE(make_folders(home, {"miniforge3", "miniforge3/bin", "anaconda3"}));  // anaconda3 has no conda
    REQUIRE(make_files(home, {"miniforge3/bin/conda"}));
    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::CondaProvider>()) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<house::core::Item> items{house::core::provide_items(providers, context_for(home), issues)};
    // /opt/conda may exist on the machine running the test: look at the user's item only.
    REQUIRE(!items.empty());
    const house::core::Item& item{items[0]};
    CHECK(item.id == "dev.conda.miniforge3@ana");
    CHECK(item.group == house::core::Group::kDeveloper);
    CHECK(item.action.id == "run");
    CHECK(item.probe.id == "command-json");
    const std::vector<std::string>* const command{item.action.parameters.list("command")};
    REQUIRE(command != nullptr);
    CHECK(*command == (std::vector<std::string>{home + "/miniforge3/bin/conda", "clean", "--all", "--yes"}));
    const std::vector<std::string>* const probe{item.probe.parameters.list("command")};
    REQUIRE(probe != nullptr);
    CHECK(*probe ==
          (std::vector<std::string>{home + "/miniforge3/bin/conda", "clean", "--all", "--dry-run", "--json"}));
    const std::vector<std::string>* const keys{item.probe.parameters.list("keys")};
    REQUIRE(keys != nullptr);
    CHECK(*keys == (std::vector<std::string>{"tarballs.total_size", "packages.total_size"}));
    CHECK(!item.checked_by_default);
    CHECK(issues.empty());
}
