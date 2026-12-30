#include <sys/stat.h>

#include <string>
#include <vector>

#include "core/store/atomic_file.hpp"
#include "core/store/settings.hpp"
#include "store_fixture.hpp"
#include "takt/core/status.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::load_settings;
using house::core::parse_settings;
using house::core::save_settings;
using house::core::serialize_settings;
using house::core::Settings;

namespace {

[[nodiscard]] Settings sample() {
    Settings settings{};
    settings.checked = {"user.cache.thumbnails", "system.apt.cache"};
    settings.unchecked = {"user.trash"};
    settings.project_folders = {"/home/ann/src", "/data/work"};
    settings.default_min_age_days = 7U;
    settings.show_absent = true;
    settings.theme = "light";
    return settings;
}

}  // namespace

TEST_CASE(settings_defaults) {
    const Settings settings{};
    CHECK(settings.checked.empty());
    CHECK(settings.default_min_age_days == 0U);
    CHECK(!settings.show_absent);
    CHECK(settings.theme == "dark");
    CHECK(!settings.update_check);
    CHECK(settings.last_update_check == 0);
    CHECK(!settings.finder_items);
    CHECK(settings.schema == 1U);
}

TEST_CASE(settings_update_check_round_trip) {
    Settings original{};
    original.update_check = true;
    original.last_update_check = 1796000000;
    original.finder_items = true;
    const auto parsed{parse_settings(serialize_settings(original))};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().finder_items);
    CHECK(parsed.value().update_check);
    CHECK(parsed.value().last_update_check == 1796000000);
    CHECK(parse_settings(R"({"update_check": 1})").status() == takt::Status::kInvalidArgument);
}

TEST_CASE(settings_round_trip) {
    const Settings original{sample()};
    const auto parsed{parse_settings(serialize_settings(original))};
    REQUIRE(parsed.has_value());
    const Settings& read{parsed.value()};
    CHECK(read.checked == original.checked);
    CHECK(read.unchecked == original.unchecked);
    CHECK(read.project_folders == original.project_folders);
    CHECK(read.default_min_age_days == 7U);
    CHECK(read.show_absent);
    CHECK(read.theme == "light");
    CHECK(read.schema == 1U);
}

TEST_CASE(settings_empty_object_gives_the_defaults) {
    const auto parsed{parse_settings("{}")};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().theme == "dark");
    CHECK(parsed.value().checked.empty());
}

TEST_CASE(settings_unknown_keys_are_skipped) {
    const auto parsed{parse_settings(
        R"({"future": {"a": [1, 2, {"b": null}]}, "theme": "light", "x": "y", "default_min_age_days": 3})")};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().theme == "light");
    CHECK(parsed.value().default_min_age_days == 3U);
}

TEST_CASE(settings_wrong_types_are_refused) {
    CHECK(parse_settings(R"({"theme": 3})").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings(R"({"checked": "a"})").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings(R"({"checked": [1]})").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings(R"({"show_absent": "yes"})").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings(R"({"default_min_age_days": -1})").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings(R"({"default_min_age_days": 1.5})").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings("[]").status() == takt::Status::kInvalidArgument);
}

TEST_CASE(settings_malformed_json_is_refused) {
    CHECK(parse_settings("").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings("{").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings(R"({"theme": "dark",})").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings(R"({"theme": "dark"} trailing)").status() == takt::Status::kInvalidArgument);
    CHECK(parse_settings("not json").status() == takt::Status::kInvalidArgument);
}

TEST_CASE(settings_of_a_newer_schema_are_not_supported) {
    CHECK(parse_settings(R"({"schema": 2, "theme": "light"})").status() == takt::Status::kNotSupported);
    // Even when a known key changed type in that version.
    CHECK(parse_settings(R"({"schema": 2, "theme": {"name": "light"}})").status() == takt::Status::kNotSupported);
    CHECK(parse_settings(R"({"schema": 1})").has_value());
}

TEST_CASE(settings_strings_are_escaped_and_read_back) {
    Settings original{};
    original.project_folders = {
        "/a \"quoted\" folder",    "back\\slash", "caf\xC3\xA9 \xE2\x82\xAC", "tab\there", "new\nline",
        std::string{"ctl\x01\x1f"}};
    original.theme = "q\"b\\";
    const std::string text{serialize_settings(original)};
    CHECK(text.find('\n') != std::string::npos);
    CHECK(text.find("tab\there") == std::string::npos);
    const auto parsed{parse_settings(text)};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().project_folders == original.project_folders);
    CHECK(parsed.value().theme == original.theme);
}

TEST_CASE(settings_unicode_escapes_are_decoded) {
    const auto parsed{parse_settings(R"({"theme": "café 😀"})")};
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().theme == "caf\xC3\xA9 \xF0\x9F\x98\x80");
}

TEST_CASE(settings_load_of_a_missing_file_gives_the_defaults) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const auto loaded{load_settings(folder.path() + "/none/settings.json")};
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().theme == "dark");
}

TEST_CASE(settings_save_and_load) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/housewerk/settings.json"};
    CHECK(save_settings(path, sample()) == takt::Status::kOk);
    struct stat info{};
    REQUIRE(::stat(path.c_str(), &info) == 0);
    CHECK((info.st_mode & 07777U) == 0600U);
    const auto loaded{load_settings(path)};
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().checked == sample().checked);
    CHECK(loaded.value().theme == "light");
}

TEST_CASE(settings_load_reports_a_damaged_file) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/settings.json"};
    REQUIRE(store_test::write_text(path, "{ broken"));
    CHECK(load_settings(path).status() == takt::Status::kInvalidArgument);
}
