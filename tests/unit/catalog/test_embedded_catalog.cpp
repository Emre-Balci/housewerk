// Every built-in catalog file: it parses, each item has a valid shape and passes its handlers' validate(), and ids are
// unique across files.

#include <cstddef>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "catalog/containers.hpp"
#include "catalog/data_providers.hpp"
#include "catalog/embedded_catalog.hpp"
#include "core/catalog/item_json.hpp"
#include "core/handlers/builtin.hpp"
#include "core/model/item.hpp"
#include "core/registry/registry.hpp"
#include "test_framework.hpp"

TEST_CASE(embedded_catalog_files_are_valid) {
    const std::vector<house::catalog::EmbeddedFile> files{house::catalog::embedded_catalog()};
    CHECK(!files.empty());
    std::set<std::string> ids{};
    for (const house::catalog::EmbeddedFile& file : files) {
        std::vector<house::core::Item> items{};
        std::vector<house::core::LoadIssue> issues{};
        const std::string source{std::string{file.area} + ".json"};
        CHECK(house::core::parse_items(file.text, source, items, issues) == takt::Status::kOk);
        for (const house::core::LoadIssue& issue : issues) {
            std::printf("  %s: %s: %s\n", issue.source.c_str(), issue.item_id.c_str(), issue.message.c_str());
        }
        CHECK(issues.empty());
        CHECK(!items.empty());
        for (const house::core::Item& item : items) {
            CHECK(house::core::check_item_shape(item) == takt::Status::kOk);
            CHECK(item.id.find('@') == std::string::npos);
            CHECK(!item.description.empty());
            CHECK(ids.insert(item.id).second);
        }
    }
}

TEST_CASE(embedded_catalog_is_in_name_order) {
    const std::vector<house::catalog::EmbeddedFile> files{house::catalog::embedded_catalog()};
    for (std::size_t index{1U}; index < files.size(); ++index) {
        CHECK(files[index - 1U].area < files[index].area);
    }
}

TEST_CASE(embedded_catalog_items_pass_their_handlers) {
    house::core::Registries registries{};
    REQUIRE(house::core::register_builtin_handlers(registries) == takt::Status::kOk);
    REQUIRE(house::catalog::register_catalog_handlers(registries) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    CHECK(house::catalog::register_data_providers(registries, issues) == takt::Status::kOk);
    for (const house::core::LoadIssue& issue : issues) {
        std::printf("  %s: %s: %s\n", issue.source.c_str(), issue.item_id.c_str(), issue.message.c_str());
    }
    CHECK(issues.empty());
    CHECK(registries.providers.size() == house::catalog::embedded_catalog().size());
}
