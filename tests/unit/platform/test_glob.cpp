#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <vector>

#include "platform/expected.hpp"
#include "platform/glob.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] bool make_folder(const std::string& path) {
    return ::mkdir(path.c_str(), 0700) == 0;
}

[[nodiscard]] bool make_file(const std::string& path) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    return (stream != nullptr) && (std::fclose(stream) == 0);
}

[[nodiscard]] bool make_link(const std::string& target, const std::string& path) {
    return ::symlink(target.c_str(), path.c_str()) == 0;
}

/// The matches of @p pattern with @p base taken off each, or {"<error>"}.
[[nodiscard]] std::vector<std::string> matches(const std::string& base, const std::string& pattern,
                                               const house::platform::GlobLimits& limits = {}) {
    const house::Expected<std::vector<std::string>> found{house::platform::expand_glob(base + pattern, limits)};
    std::vector<std::string> relative{};
    if (!found.has_value()) {
        relative.emplace_back("<error>");
    } else {
        for (const std::string& path : found.value()) {
            relative.push_back(path.substr(base.size()));
        }
    }
    return relative;
}

/// A tree for the tests:
///   tree/a/b1/x       tree/a/b2/x        tree/a/.hidden/x     tree/a/file.log   tree/a/other.txt
///   tree/a/link -> outside (a folder with x in it)       tree/a/b1/deep/er/x
///   tree/home -> tree/a   (a literal link, as /home -> /var/home)
struct Tree final {
    test::TempDirectory folder;
    std::string base{folder.path() + "/tree"};
    bool ok{make_tree()};

    [[nodiscard]] bool make_tree() const {
        const std::string a{base + "/a"};
        const std::string outside{folder.path() + "/outside"};
        return make_folder(base) && make_folder(a) && make_folder(a + "/b1") && make_folder(a + "/b2") &&
               make_folder(a + "/.hidden") && make_file(a + "/b1/x") && make_file(a + "/b2/x") &&
               make_file(a + "/.hidden/x") && make_file(a + "/file.log") && make_file(a + "/other.txt") &&
               make_folder(outside) && make_file(outside + "/x") && make_link(outside, a + "/link") &&
               make_folder(a + "/b1/deep") && make_folder(a + "/b1/deep/er") && make_file(a + "/b1/deep/er/x") &&
               make_link(a, base + "/home");
    }
};

}  // namespace

TEST_CASE(glob_literal_paths_exist_or_not) {
    const Tree tree{};
    REQUIRE(tree.ok);
    CHECK(matches(tree.base, "/a/b1/x") == std::vector<std::string>{"/a/b1/x"});
    CHECK(matches(tree.base, "/a/missing").empty());
    // A literal link is the path's own spelling: it is followed.
    CHECK(matches(tree.base, "/home/b1/x") == std::vector<std::string>{"/home/b1/x"});
}

TEST_CASE(glob_star_skips_hidden_names) {
    const Tree tree{};
    REQUIRE(tree.ok);
    CHECK(matches(tree.base, "/a/*/x") == (std::vector<std::string>{"/a/b1/x", "/a/b2/x"}));
    CHECK(matches(tree.base, "/a/.*/x") == std::vector<std::string>{"/a/.hidden/x"});
    CHECK(matches(tree.base, "/a/*.log") == std::vector<std::string>{"/a/file.log"});
    CHECK(matches(tree.base, "/a/b?") == (std::vector<std::string>{"/a/b1", "/a/b2"}));
    CHECK(matches(tree.base, "/a/b[2]") == std::vector<std::string>{"/a/b2"});
}

TEST_CASE(glob_never_enters_a_link_reached_by_a_wildcard) {
    const Tree tree{};
    REQUIRE(tree.ok);
    // "link" matches * but leads outside: it is returned as itself, never entered.
    const std::vector<std::string> top{matches(tree.base, "/a/*")};
    CHECK(top == (std::vector<std::string>{"/a/b1", "/a/b2", "/a/file.log", "/a/link", "/a/other.txt"}));
    CHECK(matches(tree.base, "/a/l*/x").empty());
    // ** skips the link and the hidden folder.
    CHECK(matches(tree.base, "/a/**/x") == (std::vector<std::string>{"/a/b1/deep/er/x", "/a/b1/x", "/a/b2/x"}));
}

TEST_CASE(glob_double_star_descends_real_folders_to_a_depth) {
    const Tree tree{};
    REQUIRE(tree.ok);
    CHECK(matches(tree.base, "/a/b1/**/x") == (std::vector<std::string>{"/a/b1/deep/er/x", "/a/b1/x"}));
    house::platform::GlobLimits shallow{};
    shallow.max_depth = 1U;
    CHECK(matches(tree.base, "/a/b1/**/x", shallow) == std::vector<std::string>{"/a/b1/x"});
    // ** after a literal link still works: the link is trusted, the folders below it must be real.
    CHECK(matches(tree.base, "/home/**/er") == std::vector<std::string>{"/home/b1/deep/er"});
}

TEST_CASE(glob_limits_refuse_incomplete_results) {
    const Tree tree{};
    REQUIRE(tree.ok);
    house::platform::GlobLimits tiny{};
    tiny.max_matches = 2U;
    CHECK(matches(tree.base, "/a/*", tiny) == std::vector<std::string>{"<error>"});
}

TEST_CASE(glob_refuses_patterns_that_are_not_normalized) {
    using house::platform::expand_glob;
    CHECK(expand_glob("relative/*").status() == takt::Status::kInvalidArgument);
    CHECK(expand_glob("/a//b").status() == takt::Status::kInvalidArgument);
    CHECK(expand_glob("/a/../b").status() == takt::Status::kInvalidArgument);
}
