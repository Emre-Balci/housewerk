// The personal items: the lost+found provider over fixture mounts in temporary folders, and the data items' shapes.

#include <sys/stat.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "catalog/embedded_catalog.hpp"
#include "catalog/personal.hpp"
#include "core/catalog/item_json.hpp"
#include "core/registry/registry.hpp"
#include "platform/mounts.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] house::platform::Mount local_mount(const std::string& point, const std::uint64_t device) {
    house::platform::Mount mount{};
    mount.device = device;
    mount.root = "/";
    mount.mount_point = point;
    mount.type = "ext4";
    mount.kind = house::platform::FsKind::kLocal;
    return mount;
}

}  // namespace

TEST_CASE(lost_found_item_lists_the_folders_that_exist) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(::mkdir((base + "/a").c_str(), 0700) == 0);
    REQUIRE(::mkdir((base + "/a/lost+found").c_str(), 0700) == 0);
    REQUIRE(::mkdir((base + "/b").c_str(), 0700) == 0);  // a disk without lost+found (btrfs, xfs)
    REQUIRE(::mkdir((base + "/c").c_str(), 0700) == 0);
    REQUIRE(::mkdir((base + "/c/lost+found").c_str(), 0700) == 0);

    house::core::CatalogContext context{};
    context.mounts.push_back(local_mount(base + "/a", 1U));
    context.mounts.push_back(local_mount(base + "/b", 2U));
    context.mounts.push_back(local_mount(base + "/c", 3U));
    house::platform::Mount network{local_mount(base + "/d", 4U)};
    network.kind = house::platform::FsKind::kNetwork;
    context.mounts.push_back(network);
    REQUIRE(::mkdir((base + "/d").c_str(), 0700) == 0);
    REQUIRE(::mkdir((base + "/d/lost+found").c_str(), 0700) == 0);

    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::LostFoundProvider>()) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<house::core::Item> items{house::core::provide_items(providers, context, issues)};
    REQUIRE(items.size() == 1U);
    CHECK(items[0].id == "personal.lost-found");
    CHECK(items[0].group == house::core::Group::kPersonal);
    CHECK(items[0].scope == house::core::Scope::kSystem);
    CHECK(items[0].action.id == "delete-contents");
    CHECK(!items[0].checked_by_default);
    CHECK(items[0].paths == (std::vector<std::string>{base + "/a/lost+found", base + "/c/lost+found"}));
    CHECK(issues.empty());
}

TEST_CASE(lost_found_item_is_left_out_without_folders) {
    const test::TempDirectory folder{};
    house::core::CatalogContext context{};
    context.mounts.push_back(local_mount(folder.path(), 1U));
    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::LostFoundProvider>()) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    CHECK(house::core::provide_items(providers, context, issues).empty());
}

TEST_CASE(personal_data_items_are_personal_and_never_ticked) {
    std::size_t personal{0U};
    for (const house::catalog::EmbeddedFile& file : house::catalog::embedded_catalog()) {
        if (file.area != "personal") {
            continue;
        }
        std::vector<house::core::Item> items{};
        std::vector<house::core::LoadIssue> issues{};
        REQUIRE(house::core::parse_items(file.text, "personal.json", items, issues) == takt::Status::kOk);
        for (const house::core::Item& item : items) {
            ++personal;
            CHECK(item.group == house::core::Group::kPersonal);
            CHECK(!item.checked_by_default);
        }
    }
    CHECK(personal >= 9U);
}
