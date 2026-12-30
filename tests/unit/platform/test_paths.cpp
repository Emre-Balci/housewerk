#include <string>
#include <string_view>

#include "platform/expected.hpp"
#include "platform/paths.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] std::string normalized(const std::string_view path) {
    house::Expected<std::string> result{house::platform::normalize_path(path)};
    return result.has_value() ? result.take() : std::string{"<error>"};
}

}  // namespace

TEST_CASE(normalize_path_removes_redundant_parts) {
    CHECK(normalized("/") == "/");
    CHECK(normalized("//") == "/");
    CHECK(normalized("/a/b") == "/a/b");
    CHECK(normalized("/a//b/") == "/a/b");
    CHECK(normalized("/a/./b/.") == "/a/b");
    CHECK(normalized("/./") == "/");
    CHECK(normalized("/a/b*/c?") == "/a/b*/c?");
    CHECK(normalized("/a/..b/c..") == "/a/..b/c..");
}

TEST_CASE(normalize_path_refuses_relative_parent_and_empty) {
    CHECK(normalized("") == "<error>");
    CHECK(normalized("a/b") == "<error>");
    CHECK(normalized("~/x") == "<error>");
    CHECK(normalized("/a/../b") == "<error>");
    CHECK(normalized("/..") == "<error>");
    const std::string with_nul{"/a\0b", 4U};
    CHECK(normalized(with_nul) == "<error>");
    CHECK(house::platform::normalize_path("x").status() == takt::Status::kInvalidArgument);
}

TEST_CASE(is_inside_compares_whole_components) {
    using house::platform::is_inside;
    CHECK(is_inside("/home/ana", "/home/ana"));
    CHECK(is_inside("/home/ana/.cache", "/home/ana"));
    CHECK(!is_inside("/home/anabel", "/home/ana"));
    CHECK(!is_inside("/home", "/home/ana"));
    CHECK(is_inside("/anything", "/"));
    CHECK(is_inside("/", "/"));
    CHECK(!is_inside("/Home/ana", "/home"));
}

TEST_CASE(parent_name_and_join) {
    using house::platform::join_path;
    using house::platform::name_of;
    using house::platform::parent_of;
    CHECK(parent_of("/a/b") == "/a");
    CHECK(parent_of("/a") == "/");
    CHECK(parent_of("/").empty());
    CHECK(name_of("/a/b") == "b");
    CHECK(name_of("/a") == "a");
    CHECK(name_of("/").empty());
    CHECK(join_path("/", "a") == "/a");
    CHECK(join_path("/a", "b") == "/a/b");
}

TEST_CASE(has_wildcard_finds_glob_characters) {
    using house::platform::has_wildcard;
    CHECK(has_wildcard("*.log"));
    CHECK(has_wildcard("file?"));
    CHECK(has_wildcard("[ab]"));
    CHECK(!has_wildcard("plain.name"));
}

TEST_CASE(expected_moves_its_value) {
    house::Expected<std::string> value{house::Expected<std::string>::success(std::string(100U, 'x'))};
    REQUIRE(value.has_value());
    CHECK(value.value().size() == 100U);
    const std::string taken{value.take()};
    CHECK(taken.size() == 100U);
    const house::Expected<std::string> error{house::Expected<std::string>::failure(takt::Status::kNotFound)};
    CHECK(!error.has_value());
    CHECK(error.status() == takt::Status::kNotFound);
}
