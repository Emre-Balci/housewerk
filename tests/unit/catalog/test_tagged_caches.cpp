// The tagged-cache provider over a fixture cache folder in the test's own temporary folder.

#include <sys/stat.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "catalog/tagged_caches.hpp"
#include "core/registry/registry.hpp"
#include "platform/environment.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] bool write_text(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

}  // namespace

TEST_CASE(cache_tags_and_id_parts) {
    CHECK(house::catalog::is_cache_tag("Signature: 8a477f597d28d172789f06886806bc55\n# made by x\n"));
    CHECK(!house::catalog::is_cache_tag("Signature: 0000\n"));
    CHECK(!house::catalog::is_cache_tag(""));
    CHECK(house::catalog::id_part_of("pip") == "pip");
    CHECK(house::catalog::id_part_of("JetBrains") == "jetbrains");
    CHECK(house::catalog::id_part_of("my.app cache") == "my-app-cache");
    CHECK(house::catalog::id_part_of(".hidden") == "hidden");
    CHECK(house::catalog::id_part_of("...").empty());
}

TEST_CASE(tagged_cache_folders_become_items) {
    const test::TempDirectory folder{};
    const std::string& home{folder.path()};
    const std::string cache{home + "/.cache"};
    REQUIRE(::mkdir(cache.c_str(), 0700) == 0);
    for (const char* const name : {"tagged", "untagged", "fontconfig", "Bad Name"}) {
        REQUIRE(::mkdir((cache + "/" + name).c_str(), 0700) == 0);
    }
    const std::string tag{"Signature: 8a477f597d28d172789f06886806bc55\n"};
    REQUIRE(write_text(cache + "/tagged/CACHEDIR.TAG", tag));
    REQUIRE(write_text(cache + "/fontconfig/CACHEDIR.TAG", tag));  // the data catalog names it already
    REQUIRE(write_text(cache + "/Bad Name/CACHEDIR.TAG", tag));
    REQUIRE(write_text(cache + "/untagged/CACHEDIR.TAG", "not a tag\n"));

    house::core::CatalogContext context{};
    house::core::TargetUser user{};
    user.account.name = "ana";
    user.account.uid = 1000U;
    house::Expected<house::platform::UserEnvironment> environment{
        house::platform::make_user_environment("ana", home, house::platform::Variables{}, "")};
    REQUIRE(environment.has_value());
    user.environment = environment.take();
    context.users.push_back(user);

    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::TaggedCachesProvider>()) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<house::core::Item> items{house::core::provide_items(providers, context, issues)};
    REQUIRE(items.size() == 2U);
    CHECK(items[0].id == "user.cache.tagged.bad-name@ana");
    CHECK(items[0].paths == (std::vector<std::string>{"${XDG_CACHE_HOME}/Bad Name"}));
    CHECK(items[1].id == "user.cache.tagged.tagged@ana");
    CHECK(items[1].action.id == "delete-contents");
    CHECK(items[1].has_owner);
    CHECK(!items[1].checked_by_default);
    CHECK(house::core::check_item_shape(items[1]) == takt::Status::kOk);
    CHECK(issues.empty());
}
