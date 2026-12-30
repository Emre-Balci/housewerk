#include <sys/stat.h>

#include <cstdio>
#include <string>
#include <string_view>

#include "platform/environment.hpp"
#include "platform/expected.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using house::platform::UserEnvironment;
using house::platform::Variables;

[[nodiscard]] UserEnvironment environment_for(const std::string_view home, const Variables& variables,
                                              const std::string_view user_dirs = {}) {
    house::Expected<UserEnvironment> made{house::platform::make_user_environment("ana", home, variables, user_dirs)};
    return made.has_value() ? made.take() : UserEnvironment{};
}

[[nodiscard]] std::string expanded(const std::string_view pattern, const UserEnvironment& environment) {
    house::Expected<std::string> result{house::platform::expand_path(pattern, environment)};
    return result.has_value() ? result.take() : std::string{"<error>"};
}

}  // namespace

TEST_CASE(xdg_folders_default_below_the_home) {
    const UserEnvironment environment{environment_for("/home/ana/", Variables{})};
    CHECK(environment.home == "/home/ana");
    CHECK(environment.config_home == "/home/ana/.config");
    CHECK(environment.cache_home == "/home/ana/.cache");
    CHECK(environment.data_home == "/home/ana/.local/share");
    CHECK(environment.state_home == "/home/ana/.local/state");
    CHECK(environment.variables.at("HOME") == "/home/ana");
    CHECK(environment.variables.at("USER") == "ana");
}

TEST_CASE(xdg_variables_are_used_only_when_absolute) {
    const Variables variables{
        {"XDG_CACHE_HOME", "/fast/cache/"}, {"XDG_CONFIG_HOME", "relative/config"}, {"XDG_DATA_HOME", ""}};
    const UserEnvironment environment{environment_for("/home/ana", variables)};
    CHECK(environment.cache_home == "/fast/cache");
    CHECK(environment.config_home == "/home/ana/.config");
    CHECK(environment.data_home == "/home/ana/.local/share");
    CHECK(environment.variables.at("XDG_CACHE_HOME") == "/fast/cache");
}

TEST_CASE(root_home_gives_single_slashes) {
    const UserEnvironment environment{environment_for("/", Variables{})};
    CHECK(environment.cache_home == "/.cache");
}

TEST_CASE(a_relative_home_is_refused) {
    CHECK(!house::platform::make_user_environment("ana", "home/ana", Variables{}, {}).has_value());
    CHECK(!house::platform::make_user_environment("ana", "/home/../ana", Variables{}, {}).has_value());
}

TEST_CASE(user_dirs_are_parsed_like_xdg_user_dirs) {
    const std::string_view text{
        "# comment\n"
        "XDG_DOWNLOAD_DIR=\"$HOME/Downloads\"\n"
        "  XDG_DESKTOP_DIR=\"$HOME\"\r\n"
        "XDG_MUSIC_DIR=\"/data/music/\"\n"
        "XDG_VIDEOS_DIR=\"relative\"\n"
        "XDG_PICTURES_DIR=$HOME/unquoted\n"
        "OTHER_DIR=\"$HOME/x\"\n"
        "XDG_TEMPLATES_DIR=\"$HOMEX/y\"\n"};
    const Variables found{house::platform::parse_user_dirs(text, "/home/ana")};
    CHECK(found.size() == 3U);
    CHECK(found.at("XDG_DOWNLOAD_DIR") == "/home/ana/Downloads");
    CHECK(found.at("XDG_DESKTOP_DIR") == "/home/ana");
    CHECK(found.at("XDG_MUSIC_DIR") == "/data/music");
}

TEST_CASE(expand_path_replaces_home_and_variables) {
    const UserEnvironment environment{
        environment_for("/home/ana", Variables{{"GOCACHE", "/build/go"}}, "XDG_DOWNLOAD_DIR=\"$HOME/Down\"\n")};
    CHECK(expanded("~", environment) == "/home/ana");
    CHECK(expanded("~/.cache/pip", environment) == "/home/ana/.cache/pip");
    CHECK(expanded("$HOME/.npm/_cacache", environment) == "/home/ana/.npm/_cacache");
    CHECK(expanded("${XDG_CACHE_HOME}/thumbnails/*", environment) == "/home/ana/.cache/thumbnails/*");
    CHECK(expanded("$GOCACHE", environment) == "/build/go");
    CHECK(expanded("${XDG_DOWNLOAD_DIR}/*.iso", environment) == "/home/ana/Down/*.iso");
    CHECK(expanded("/var/cache/apt/archives/*.deb", environment) == "/var/cache/apt/archives/*.deb");
}

TEST_CASE(expand_path_refuses_what_it_cannot_resolve) {
    const UserEnvironment environment{environment_for("/home/ana", Variables{{"EMPTY", ""}, {"REL", "rel"}})};
    using house::platform::expand_path;
    CHECK(expand_path("$UNSET/x", environment).status() == takt::Status::kNotFound);
    CHECK(expand_path("$EMPTY/x", environment).status() == takt::Status::kNotFound);
    CHECK(expand_path("$REL/x", environment).status() == takt::Status::kInvalidArgument);
    CHECK(expand_path("~bob/x", environment).status() == takt::Status::kInvalidArgument);
    CHECK(expand_path("/a/$/b", environment).status() == takt::Status::kInvalidArgument);
    CHECK(expand_path("/a/${HOME", environment).status() == takt::Status::kInvalidArgument);
    CHECK(expand_path("/a/$1x", environment).status() == takt::Status::kInvalidArgument);
    CHECK(expand_path("~/../etc", environment).status() == takt::Status::kInvalidArgument);
    CHECK(expand_path("relative/x", environment).status() == takt::Status::kInvalidArgument);
}

TEST_CASE(read_user_dirs_reads_only_regular_files) {
    const test::TempDirectory folder{};
    REQUIRE(!folder.path().empty());
    CHECK(house::platform::read_user_dirs(folder.path()).empty());
    const std::string file{folder.entry("user-dirs.dirs")};
    std::FILE* const stream{std::fopen(file.c_str(), "w")};
    REQUIRE(stream != nullptr);
    CHECK(std::fputs("XDG_DOWNLOAD_DIR=\"$HOME/D\"\n", stream) >= 0);
    CHECK(std::fclose(stream) == 0);
    CHECK(house::platform::read_user_dirs(folder.path()) == "XDG_DOWNLOAD_DIR=\"$HOME/D\"\n");
}

TEST_CASE(read_user_dirs_does_not_block_on_a_fifo) {
    const test::TempDirectory folder{};
    REQUIRE(!folder.path().empty());
    REQUIRE(::mkfifo(folder.entry("user-dirs.dirs").c_str(), 0600) == 0);
    CHECK(house::platform::read_user_dirs(folder.path()).empty());
}

TEST_CASE(process_variables_include_path) {
    const Variables variables{house::platform::process_variables()};
    CHECK(variables.count("PATH") == 1U);
}
