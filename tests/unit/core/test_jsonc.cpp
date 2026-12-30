// Changing one setting of a hand-edited JSON file: comments, trailing commas and formatting are kept.

#include <string>

#include "core/store/jsonc.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] std::string set(const std::string& text, const std::string& value = "1024") {
    const house::Expected<std::string> result{
        house::core::set_jsonc_member(text, "C_Cpp.intelliSenseCacheSize", value)};
    CHECK(result.has_value());
    return result.has_value() ? result.value() : std::string{};
}

}  // namespace

TEST_CASE(jsonc_member_is_found_past_comments_and_strings) {
    const std::string text{
        "{\n  // \"C_Cpp.intelliSenseCacheSize\": 1,\n  /* {\"x\": */ \"a\": {\"b\": [1, \"}\"]},\n"
        "  \"C_Cpp.intelliSenseCacheSize\": 5120, // the default\n}\n"};
    house::core::JsoncMember member{};
    REQUIRE(house::core::find_jsonc_member(text, "C_Cpp.intelliSenseCacheSize", member) == takt::Status::kOk);
    CHECK(member.found);
    CHECK(text.substr(member.value_begin, member.value_end - member.value_begin) == "5120");
    CHECK(house::core::find_jsonc_member(text, "missing", member) == takt::Status::kOk);
    CHECK(!member.found);
    CHECK(house::core::find_jsonc_member("[1, 2]", "a", member) == takt::Status::kInvalidArgument);
    CHECK(house::core::find_jsonc_member("{\"a\": 1", "a", member) == takt::Status::kInvalidArgument);
    CHECK(house::core::find_jsonc_member("{/* open", "a", member) == takt::Status::kInvalidArgument);
}

TEST_CASE(jsonc_value_is_replaced_in_place) {
    CHECK(set("{\n    // keep me\n    \"C_Cpp.intelliSenseCacheSize\": 5120,\n    \"x\": 1\n}\n") ==
          "{\n    // keep me\n    \"C_Cpp.intelliSenseCacheSize\": 1024,\n    \"x\": 1\n}\n");
}

TEST_CASE(jsonc_member_is_added_after_the_last_one) {
    CHECK(set("{\n    \"editor.fontSize\": 14\n}\n") ==
          "{\n    \"editor.fontSize\": 14,\n    \"C_Cpp.intelliSenseCacheSize\": 1024\n}\n");
    CHECK(set("{\n    \"editor.fontSize\": 14,\n}\n") ==
          "{\n    \"editor.fontSize\": 14,\n    \"C_Cpp.intelliSenseCacheSize\": 1024\n}\n");
    CHECK(set("{}") == "{\n    \"C_Cpp.intelliSenseCacheSize\": 1024\n}");
    CHECK(set("") == "{\n    \"C_Cpp.intelliSenseCacheSize\": 1024\n}\n");
    CHECK(set("  \n") == "{\n    \"C_Cpp.intelliSenseCacheSize\": 1024\n}\n");
}

TEST_CASE(jsonc_member_is_added_after_the_real_trailing_comma) {
    // A comma inside the comment between the last value and its comma is not the one to write after.
    CHECK(set("{\"a\": 1 /* one, two */, }") ==
          "{\"a\": 1 /* one, two */,\n    \"C_Cpp.intelliSenseCacheSize\": 1024 }");
    CHECK(set("{\"a\": 1 // one, two\n, // three, four\n}") ==
          "{\"a\": 1 // one, two\n,\n    \"C_Cpp.intelliSenseCacheSize\": 1024 // three, four\n}");
}

TEST_CASE(jsonc_refuses_what_is_not_an_object) {
    CHECK(!house::core::set_jsonc_member("[]", "a", "1").has_value());
    CHECK(!house::core::set_jsonc_member("{\"a\" 1}", "a", "1").has_value());
    CHECK(!house::core::set_jsonc_member("{\"a\": 1 \"b\": 2}", "a", "1").has_value());
}
