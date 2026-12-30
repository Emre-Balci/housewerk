#include <string>

#include "cli/usage_options.hpp"
#include "test_framework.hpp"

using house::cli::parse_usage;
using house::cli::UsageInfo;

TEST_CASE(usage_flags_values_and_a_path) {
    const UsageInfo info{parse_usage("[PATH] [--depth=N] [--items] [--json]")};
    REQUIRE(info.options.size() == 3U);
    CHECK(info.options[0U].name == "depth");
    CHECK(info.options[0U].has_value);
    CHECK(!info.options[0U].path);
    CHECK(info.options[1U].name == "items");
    CHECK(!info.options[1U].has_value);
    CHECK(info.takes_path);
    CHECK(info.words.empty());
}

TEST_CASE(usage_choices_and_paths_of_values) {
    const UsageInfo info{
        parse_usage("[--notify=auto|desktop|log|none] [--exec=/ABSOLUTE/PROGRAM] [--mount=/] "
                    "[--custom-items=FILE] [--user=U,..]")};
    REQUIRE(info.options.size() == 5U);
    CHECK(info.options[0U].choices == (std::vector<std::string>{"auto", "desktop", "log", "none"}));
    CHECK(info.options[1U].path);
    CHECK(info.options[2U].path);
    CHECK(info.options[3U].name == "custom-items");
    CHECK(info.options[3U].path);
    CHECK(info.options[4U].choices.empty());
    CHECK(!info.options[4U].path);
    CHECK(!info.takes_path);
}

TEST_CASE(usage_groups_alternatives_and_repeats) {
    const UsageInfo info{
        parse_usage("(--group=G,.. | --item=ID ... | --ticked) [--dry-run] [--user=U,.. | --all-users]")};
    REQUIRE(info.options.size() == 6U);
    CHECK(info.options[0U].name == "group");
    CHECK(info.options[1U].name == "item");
    CHECK(info.options[2U].name == "ticked");
    CHECK(info.options[3U].name == "dry-run");
    CHECK(info.options[5U].name == "all-users");
    CHECK(!info.options[5U].has_value);
}

TEST_CASE(usage_words_of_subcommands) {
    const UsageInfo info{parse_usage("[show] | set [--weekly] [--at=HH:MM] [--developer] | remove")};
    CHECK(info.words == (std::vector<std::string>{"show", "set", "remove"}));
    REQUIRE(info.options.size() == 3U);
    CHECK(info.options[1U].name == "at");
    CHECK(info.options[1U].has_value);
}

TEST_CASE(usage_empty_and_odd_texts_give_a_result) {
    CHECK(parse_usage("").options.empty());
    CHECK(parse_usage("--stdio").options.size() == 1U);
    CHECK(parse_usage("-- --- --=x -x [] ()").options.empty());
    CHECK(parse_usage("--a --a=b").options.size() == 1U);
}
