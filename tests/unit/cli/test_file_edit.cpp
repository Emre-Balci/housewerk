#include <string>
#include <string_view>
#include <vector>

#include "cli/file_edit.hpp"
#include "cli/store_support.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

using house::cli::append_line;
using house::cli::choose_editor;
using house::cli::has_line;
using house::cli::parse_simple_arguments;
using house::cli::SimpleArguments;
using house::cli::SimpleSpec;
using house::cli::split_command;

TEST_CASE(append_line_to_an_empty_file) {
    CHECK(append_line("", "/tmp/x") == "/tmp/x\n");
}

TEST_CASE(append_line_keeps_earlier_lines_and_ends_with_a_newline) {
    CHECK(append_line("# mine\n/a\n", "/b") == "# mine\n/a\n/b\n");
}

TEST_CASE(append_line_starts_a_new_line_when_the_final_newline_is_missing) {
    CHECK(append_line("/a", "/b") == "/a\n/b\n");
    CHECK(append_line("/a\r\n/c", "/b") == "/a\r\n/c\n/b\n");
}

TEST_CASE(has_line_finds_a_line_ignoring_spaces_and_cr) {
    CHECK(has_line("/a\n  /b  \r\n/c", "/b"));
    CHECK(has_line("/a\n/c", " /c "));
    CHECK(!has_line("/a\n/bb\n", "/b"));
    CHECK(!has_line("", "/b"));
    CHECK(!has_line("/a\n", ""));
}

TEST_CASE(choose_editor_prefers_visual_then_editor) {
    CHECK(choose_editor("vim", "nano") == "vim");
    CHECK(choose_editor("", "nano") == "nano");
    CHECK(choose_editor("   ", " code -w ") == "code -w");
    CHECK(choose_editor("", "").empty());
}

TEST_CASE(split_command_splits_at_blanks) {
    CHECK(split_command("code -w  --new") == (std::vector<std::string>{"code", "-w", "--new"}));
    CHECK(split_command("  ").empty());
    CHECK(split_command("nano") == (std::vector<std::string>{"nano"}));
}

namespace {

[[nodiscard]] takt::Status parse(const std::vector<std::string_view>& tokens, const SimpleSpec& spec,
                                 SimpleArguments& arguments) {
    std::string error{};
    return parse_simple_arguments(takt::Span<const std::string_view>{tokens.data(), tokens.size()}, spec, arguments,
                                  error);
}

}  // namespace

TEST_CASE(simple_arguments_accept_the_allowed_options) {
    SimpleSpec spec{};
    spec.json = true;
    spec.last = true;
    SimpleArguments arguments{};
    CHECK(takt::is_ok(parse({"--json", "--last=5"}, spec, arguments)));
    CHECK(arguments.json);
    CHECK(arguments.has_last);
    CHECK(arguments.last_text == "5");
}

TEST_CASE(simple_arguments_refuse_what_is_not_allowed) {
    SimpleSpec spec{};
    spec.json = true;
    SimpleArguments one{};
    CHECK(!takt::is_ok(parse({"--last=5"}, spec, one)));
    SimpleArguments two{};
    CHECK(!takt::is_ok(parse({"--json", "--json"}, spec, two)));
    SimpleArguments three{};
    CHECK(!takt::is_ok(parse({"extra"}, spec, three)));
    SimpleArguments four{};
    CHECK(!takt::is_ok(parse({"--nope"}, spec, four)));
}

TEST_CASE(simple_arguments_count_positionals_and_honour_the_double_dash) {
    SimpleSpec spec{};
    spec.min_positionals = 1U;
    spec.max_positionals = 1U;
    SimpleArguments none{};
    CHECK(!takt::is_ok(parse({}, spec, none)));
    SimpleArguments dashed{};
    CHECK(takt::is_ok(parse({"--", "--odd"}, spec, dashed)));
    CHECK(dashed.positionals.size() == 1U);
    CHECK(dashed.positionals.front() == "--odd");
    SimpleArguments two{};
    CHECK(!takt::is_ok(parse({"/a", "/b"}, spec, two)));
}
