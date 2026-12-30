// The hidden and reference items: the other users' homes over a fixture /etc/passwd, and the shapes of the data items.

#include <sys/stat.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "catalog/embedded_catalog.hpp"
#include "catalog/hidden.hpp"
#include "core/catalog/item_json.hpp"
#include "core/registry/registry.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] bool write_text(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

}  // namespace

TEST_CASE(other_homes_are_reference_items_of_the_other_people) {
    const test::TempDirectory folder{};
    const std::string& prefix{folder.path()};
    REQUIRE(::mkdir((prefix + "/etc").c_str(), 0700) == 0);
    REQUIRE(write_text(prefix + "/etc/passwd",
                       "root:x:0:0:root:/root:/bin/bash\n"
                       "ana:x:1000:1000::/home/ana:/bin/bash\n"
                       "bob:x:1001:1001::/home/bob:/bin/bash\n"
                       "svc:x:1002:1002::/var/svc:/usr/sbin/nologin\n"
                       "nobody:x:65534:65534::/nonexistent:/usr/sbin/nologin\n"));
    house::core::CatalogContext context{};
    context.roots.prefix = prefix;
    house::core::TargetUser ana{};
    ana.account.name = "ana";
    ana.account.uid = 1000U;
    context.users.push_back(ana);

    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::OtherHomesProvider>()) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<house::core::Item> items{house::core::provide_items(providers, context, issues)};
    REQUIRE(items.size() == 1U);
    CHECK(items[0].id == "hidden.home.bob");
    CHECK(items[0].group == house::core::Group::kReference);
    CHECK(items[0].scope == house::core::Scope::kSystem);
    CHECK(items[0].action.id == "none");
    CHECK(items[0].probe.id == "size");
    CHECK(!items[0].count_in_total);
    CHECK(items[0].paths == (std::vector<std::string>{"/home/bob"}));
    CHECK(house::core::check_item_shape(items[0]) == takt::Status::kOk);
    CHECK(issues.empty());

    // Without a passwd file there is nothing to list.
    house::core::CatalogContext bare{};
    bare.roots.prefix = prefix + "/missing";
    CHECK(house::core::provide_items(providers, bare, issues).empty());
}

TEST_CASE(reference_data_items_are_never_cleaned_or_ticked) {
    std::size_t reference{0U};
    for (const house::catalog::EmbeddedFile& file : house::catalog::embedded_catalog()) {
        std::vector<house::core::Item> items{};
        std::vector<house::core::LoadIssue> issues{};
        REQUIRE(house::core::parse_items(file.text, std::string{file.area} + ".json", items, issues) ==
                takt::Status::kOk);
        for (const house::core::Item& item : items) {
            const bool hidden_tag{!item.tags.empty() && (item.tags.front() == "hidden")};
            if ((item.group == house::core::Group::kReference) || hidden_tag) {
                ++reference;
                CHECK(item.group == house::core::Group::kReference);
                CHECK(item.action.id == "none");
                CHECK(item.probe.id == "size");
                CHECK(!item.checked_by_default);
                CHECK(!item.count_in_total);
            }
        }
    }
    CHECK(reference >= 10U);
}
