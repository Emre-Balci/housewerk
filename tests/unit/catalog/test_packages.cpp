// Snaps and flatpaks: parsing what the managers print, and the providers with fake managers (scripts in the test's
// own temporary folder, found through the providers' search path).

#include <sys/stat.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "catalog/packages.hpp"
#include "core/registry/registry.hpp"
#include "platform/users.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] bool write_script(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written && (::chmod(path.c_str(), 0700) == 0);
}

constexpr const char* kSnapList{
    "Name      Version   Rev    Tracking       Publisher   Notes\n"
    "core22    2026      3177   latest/stable  canonical   base\n"
    "core22    2026      2292   latest/stable  canonical   base,disabled\n"
    "firefox   140.0     7559   latest/stable  mozilla     disabled\n"
    "firefox   141.0     7600   latest/stable  mozilla     -\n"
    "gtk-common-themes 0.1 1535 latest/stable  canonical   -\n"
    "snapd     2.70      24792  latest/stable  canonical   snapd\n"};

}  // namespace

TEST_CASE(snap_list_is_parsed) {
    const std::vector<house::catalog::SnapEntry> snaps{house::catalog::parse_snap_list(kSnapList)};
    REQUIRE(snaps.size() == 6U);
    CHECK(snaps[0].name == "core22");
    CHECK(snaps[0].base);
    CHECK(!snaps[0].disabled);
    CHECK(snaps[1].disabled);
    CHECK(snaps[2].name == "firefox");
    CHECK(snaps[2].revision == "7559");
    CHECK(snaps[2].disabled);
    CHECK(!house::catalog::is_shared_snap(snaps[3]));
    CHECK(house::catalog::is_shared_snap(snaps[4]));
    CHECK(house::catalog::is_shared_snap(snaps[5]));
    CHECK(house::catalog::parse_snap_list("").empty());
}

TEST_CASE(flatpak_list_is_parsed) {
    const std::vector<house::catalog::FlatpakApp> apps{
        house::catalog::parse_flatpak_list("org.gimp.GIMP\tsystem\ncom.spotify.Client\tuser\nbroken\n")};
    REQUIRE(apps.size() == 2U);
    CHECK(apps[0].id == "org.gimp.GIMP");
    CHECK(apps[0].system);
    CHECK(!apps[1].system);
}

TEST_CASE(package_providers_make_items_from_the_managers) {
    const test::TempDirectory folder{};
    REQUIRE(write_script(folder.path() + "/snap", std::string{"#!/bin/sh\ncat <<'EOF'\n"} + kSnapList + "EOF\n"));
    REQUIRE(write_script(folder.path() + "/flatpak",
                         "#!/bin/sh\nprintf 'org.gimp.GIMP\\tsystem\\ncom.spotify.Client\\tuser\\n'\n"));

    house::core::CatalogContext context{};
    context.identity.real_uid = 1000U;
    context.identity.effective_uid = 1000U;
    house::core::TargetUser user{};
    user.account.name = "ana";
    user.account.uid = 1000U;
    user.environment.home = "/home/ana";
    context.users.push_back(user);

    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::SnapProvider>(folder.path())) == takt::Status::kOk);
    REQUIRE(providers.add(std::make_unique<house::catalog::FlatpakProvider>(folder.path())) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<house::core::Item> items{house::core::provide_items(providers, context, issues)};

    std::vector<std::string> ids{};
    for (const house::core::Item& item : items) {
        ids.push_back(item.id);
        CHECK(house::core::check_item_shape(item) == takt::Status::kOk);
    }
    CHECK(ids == (std::vector<std::string>{"system.snap.revision.core22.2292", "system.snap.revision.firefox.7559",
                                           "packages.snap.firefox", "packages.flatpak.org-gimp-gimp",
                                           "packages.flatpak.com-spotify-client@ana"}));
    REQUIRE(items.size() == 5U);
    CHECK(items[1].action.parameters.list("command") != nullptr);
    CHECK(*items[1].action.parameters.list("command") ==
          (std::vector<std::string>{"snap", "remove", "firefox", "--revision=7559"}));
    CHECK(items[2].group == house::core::Group::kPackages);
    CHECK(!items[2].checked_by_default);
    CHECK(*items[2].action.parameters.text("interruptible") == "false");
    CHECK(items[3].scope == house::core::Scope::kSystem);
    CHECK(items[4].has_owner);

    // As root, the user's own flatpaks are not listed (flatpak would list root's).
    context.identity.effective_uid = 0U;
    const std::vector<house::core::Item> as_root{house::core::provide_items(providers, context, issues)};
    CHECK(as_root.size() == 4U);

    // No managers installed: no items, no problems.
    house::core::ProviderRegistry none{};
    REQUIRE(none.add(std::make_unique<house::catalog::SnapProvider>(folder.path() + "/empty")) == takt::Status::kOk);
    CHECK(house::core::provide_items(none, context, issues).empty());
}

TEST_CASE(appimages_become_items_one_by_one) {
    const test::TempDirectory folder{};
    const std::string& home{folder.path()};
    REQUIRE(::mkdir((home + "/Applications").c_str(), 0700) == 0);
    REQUIRE(write_script(home + "/Applications/Kdenlive-24.08.AppImage", "#!/bin/sh\n"));
    REQUIRE(write_script(home + "/Applications/notes.txt", "x"));
    house::core::CatalogContext context{};
    house::core::TargetUser user{};
    user.account.name = "ana";
    user.account.uid = 1000U;
    user.environment.home = home;
    context.users.push_back(user);
    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::AppImageProvider>()) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<house::core::Item> items{house::core::provide_items(providers, context, issues)};
    REQUIRE(items.size() == 1U);
    CHECK(items[0].id == "packages.appimage.kdenlive-24-08@ana");
    CHECK(items[0].group == house::core::Group::kPackages);
    CHECK(items[0].paths == (std::vector<std::string>{home + "/Applications/Kdenlive-24.08.AppImage"}));
    CHECK(house::core::check_item_shape(items[0]) == takt::Status::kOk);
}
