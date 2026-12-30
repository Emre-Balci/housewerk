// Old editor and IDE versions: the version rules, and the providers over a fixture home in a temporary folder.

#include <sys/stat.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "catalog/editors.hpp"
#include "catalog/versions.hpp"
#include "core/registry/registry.hpp"
#include "platform/environment.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::catalog::version_less;
using house::catalog::version_numbers;

namespace {

[[nodiscard]] bool write_text(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

[[nodiscard]] bool make_folders(const std::string& base, const std::vector<std::string>& folders) {
    bool ok{true};
    for (const std::string& folder : folders) {
        std::string path{base};
        path += '/';
        path += folder;
        ok = ok && (::mkdir(path.c_str(), 0700) == 0);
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

}  // namespace

TEST_CASE(versions_compare_as_numbers) {
    CHECK(version_numbers("1.10.0") == (std::vector<std::uint64_t>{1U, 10U, 0U}));
    CHECK(version_numbers("2023.2-eap") == (std::vector<std::uint64_t>{2023U, 2U}));
    CHECK(version_numbers("x1").empty());
    CHECK(version_numbers("").empty());
    CHECK(version_less(version_numbers("1.9.3"), version_numbers("1.10.0")));
    CHECK(!version_less(version_numbers("1.10.0"), version_numbers("1.9.3")));
    CHECK(!version_less(version_numbers("1.2"), version_numbers("1.2.0")));
    CHECK(version_less(version_numbers("1.2"), version_numbers("1.2.1")));
}

TEST_CASE(extension_and_product_folders_are_split) {
    const house::catalog::ExtensionFolder plain{house::catalog::parse_extension_folder("ms-python.python-2024.2.0")};
    CHECK(plain.id == "ms-python.python");
    CHECK(plain.version == (std::vector<std::uint64_t>{2024U, 2U, 0U}));
    const house::catalog::ExtensionFolder target{
        house::catalog::parse_extension_folder("ms-vscode.cpptools-1.35.6-linux-x64")};
    CHECK(target.id == "ms-vscode.cpptools");
    const house::catalog::ExtensionFolder dashed{
        house::catalog::parse_extension_folder("ms-vscode.cpptools-extension-pack-1.5.1")};
    CHECK(dashed.id == "ms-vscode.cpptools-extension-pack");
    CHECK(house::catalog::parse_extension_folder("extensions.json").id.empty());
    CHECK(house::catalog::parse_extension_folder("nodots-1.2.3").id.empty());

    const house::catalog::ProductFolder idea{house::catalog::parse_product_folder("IntelliJIdea2023.2")};
    CHECK(idea.product == "IntelliJIdea");
    CHECK(idea.version == (std::vector<std::uint64_t>{2023U, 2U}));
    CHECK(house::catalog::parse_product_folder("Toolbox").product.empty());
    CHECK(house::catalog::parse_product_folder("2023.2").product.empty());
}

TEST_CASE(old_extension_versions_keep_the_newest_and_the_installed) {
    const std::vector<std::string> names{
        "a.b-1.9.0", "a.b-1.10.0", "c.d-2.0.0-linux-x64", "c.d-1.0.0-linux-x64", "e.f-3.0.0", "e.f-2.0.0", "g.h-1.0.0"};
    const std::set<std::string, std::less<>> installed{"e.f-2.0.0"};  // pinned to an older version: kept
    const std::set<std::string, std::less<>> obsolete{"g.h-1.0.0"};
    const std::vector<std::string> old{house::catalog::old_extension_folders(names, installed, obsolete)};
    CHECK(old == (std::vector<std::string>{"a.b-1.9.0", "c.d-1.0.0-linux-x64", "g.h-1.0.0"}));
    CHECK((house::catalog::old_product_folders({"CLion2023.1", "CLion2024.1", "PyCharmCE2023.3", "Toolbox"})) ==
          (std::vector<std::string>{"CLion2023.1"}));
}

TEST_CASE(extension_lists_are_read) {
    const std::set<std::string, std::less<>> installed{house::catalog::installed_extensions(
        R"([{"identifier": {"id": "a.b"}, "relativeLocation": "a.b-1.10.0", "metadata": {"x": [1, 2]}},
            {"relativeLocation": "c.d-2.0.0"}])")};
    CHECK(installed == (std::set<std::string, std::less<>>{"a.b-1.10.0", "c.d-2.0.0"}));
    CHECK(house::catalog::installed_extensions("not json").empty());
    CHECK(house::catalog::obsolete_extensions(R"({"a.b-1.9.0": true, "x.y-1.0.0": false})") ==
          (std::set<std::string, std::less<>>{"a.b-1.9.0"}));
}

TEST_CASE(editor_providers_make_items_of_old_versions) {
    const test::TempDirectory folder{};
    const std::string& home{folder.path()};
    REQUIRE(make_folders(
        home, {".vscode", ".vscode/extensions", ".vscode/extensions/a.b-1.9.0", ".vscode/extensions/a.b-1.10.0",
               ".cache", ".cache/JetBrains", ".cache/JetBrains/CLion2023.1", ".cache/JetBrains/CLion2024.1", ".local",
               ".local/share", ".local/share/JetBrains", ".local/share/JetBrains/CLion2023.1"}));
    REQUIRE(write_text(home + "/.vscode/extensions/extensions.json", R"([{"relativeLocation": "a.b-1.10.0"}])"));

    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::ExtensionVersionsProvider>()) == takt::Status::kOk);
    REQUIRE(providers.add(std::make_unique<house::catalog::JetBrainsProvider>()) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<house::core::Item> items{house::core::provide_items(providers, context_for(home), issues)};
    REQUIRE(items.size() == 2U);
    CHECK(items[0].id == "editor.vscode.old-extensions@ana");
    CHECK(items[0].paths == (std::vector<std::string>{home + "/.vscode/extensions/a.b-1.9.0"}));
    CHECK(items[0].guard_process == (std::vector<std::string>{"code"}));
    CHECK(items[1].id == "ide.jetbrains.old-versions@ana");
    CHECK(items[1].paths == (std::vector<std::string>{home + "/.cache/JetBrains/CLion2023.1",
                                                      home + "/.local/share/JetBrains/CLion2023.1"}));
    CHECK(issues.empty());
}
