// The user's exclusions, with the cases of DiskCleaner's harness carried over to Linux paths.

#include <string>
#include <vector>

#include "core/guards/exclusions.hpp"
#include "platform/environment.hpp"
#include "test_framework.hpp"

using house::core::Exclusions;

namespace {

[[nodiscard]] house::platform::UserEnvironment ana() {
    house::platform::Variables variables{};
    variables["PROJECTS"] = "/home/ana/src";
    house::Expected<house::platform::UserEnvironment> environment{
        house::platform::make_user_environment("ana", "/home/ana", variables, "")};
    CHECK(environment.has_value());
    return environment.take();
}

}  // namespace

TEST_CASE(exclusions_parse_bom_comments_items_and_ignored_lines) {
    const Exclusions parsed{
        Exclusions::parse("\xEF\xBB\xBF# comment\r\n"
                          "\r\n"
                          "  /home/ana/sub/keepme.txt  \r\n"
                          "ITEM: user.cache.pip \r\n"
                          "item:browser.firefox.cache@ana\n"
                          "relative/path\n"
                          "~/Downloads/*.iso\n"
                          "$PROJECTS/keep\n"
                          "$UNSET/thing\n"
                          "/home/ana/**/node_modules\n"
                          "/\n"
                          "item:Not An Id\n"
                          "/home/ana/../etc\n",
                          ana())};
    CHECK(parsed.paths() ==
          (std::vector<std::string>{"/home/ana/sub/keepme.txt", "/home/ana/Downloads/*.iso", "/home/ana/src/keep"}));
    CHECK(parsed.items() == (std::vector<std::string>{"user.cache.pip", "browser.firefox.cache@ana"}));
    REQUIRE(parsed.ignored().size() == 6U);
    CHECK(parsed.ignored()[0].line == 6U);
    CHECK(parsed.ignored()[0].text == "relative/path");
    CHECK(parsed.ignored()[1].line == 9U);
    CHECK(parsed.ignored()[2].line == 10U);
    CHECK(parsed.ignored()[3].line == 11U);
    CHECK(parsed.ignored()[4].line == 12U);
    CHECK(parsed.ignored()[5].line == 13U);
}

TEST_CASE(exclusions_cover_the_path_and_below_and_folders_above_contain_it) {
    Exclusions exclusions{};
    CHECK(exclusions.add_path("/tmp/plan/sub/keepme.txt"));
    CHECK(exclusions.excludes_path("/tmp/plan/sub/keepme.txt"));
    CHECK(exclusions.excludes_path("/tmp/plan/sub/keepme.txt/deeper"));
    CHECK(!exclusions.excludes_path("/tmp/plan/sub"));
    CHECK(exclusions.contains_excluded("/tmp/plan/sub"));
    CHECK(exclusions.contains_excluded("/tmp/plan"));
    CHECK(!exclusions.contains_excluded("/tmp/plan/sub/keepme.txt"));
    // Whole components: a longer name is another file; Linux names are case-sensitive.
    CHECK(!exclusions.excludes_path("/tmp/plan/sub/keepme.txt2"));
    CHECK(!exclusions.excludes_path("/tmp/plan/SUB/keepme.txt"));
    CHECK(!exclusions.contains_excluded("/tmp/plan/other"));
}

TEST_CASE(exclusions_wildcards_match_components_including_hidden_names) {
    Exclusions exclusions{};
    CHECK(exclusions.add_path("/tmp/plan/*.tmp"));
    CHECK(exclusions.add_path("/home/*/keep"));
    CHECK(exclusions.excludes_path("/tmp/plan/a.tmp"));
    CHECK(exclusions.excludes_path("/tmp/plan/.hidden.tmp"));
    CHECK(!exclusions.excludes_path("/tmp/plan/a.tmp.bak"));
    CHECK(exclusions.contains_excluded("/tmp/plan"));
    CHECK(exclusions.excludes_path("/home/ana/keep/file"));
    CHECK(exclusions.contains_excluded("/home/bob"));
    CHECK(!exclusions.contains_excluded("/home/bob/other"));
    CHECK(!exclusions.add_path("relative"));
    CHECK(!exclusions.add_path("/"));
    CHECK(!exclusions.add_path("/home/**/x"));
}

TEST_CASE(exclusions_of_items_by_id_and_base_id) {
    Exclusions exclusions{};
    CHECK(exclusions.add_item("user.cache.pip"));
    CHECK(exclusions.add_item("browser.firefox.cache@ana"));
    CHECK(!exclusions.add_item("Bad"));
    CHECK(exclusions.excludes_item("user.cache.pip"));
    CHECK(exclusions.excludes_item("user.cache.pip@ana"));
    CHECK(exclusions.excludes_item("user.cache.pip@bob"));
    CHECK(exclusions.excludes_item("browser.firefox.cache@ana"));
    CHECK(!exclusions.excludes_item("browser.firefox.cache@bob"));
    CHECK(!exclusions.excludes_item("browser.firefox.cache"));
    CHECK(!exclusions.excludes_item("user.cache.pipx"));
}
