#include <string>

#include "cli/doc_render.hpp"
#include "test_framework.hpp"

using house::cli::DocSet;
using house::cli::make_command_doc;

namespace {

DocSet sample() {
    DocSet docs{};
    docs.version = "1.2.3";
    docs.commands.push_back(make_command_doc("explore", "Shows what fills a folder", "[PATH] [--depth=N] [--json]"));
    docs.commands.push_back(
        make_command_doc("check-space", "Warns when it's low", "[--notify=auto|log|none] [--mount=/]"));
    docs.commands.push_back(make_command_doc("schedule", "Sets the schedule", "[show] | set [--at=HH:MM] | remove"));
    return docs;
}

bool has(const std::string& text, const std::string_view part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE(roff_escape_makes_text_literal) {
    CHECK(house::cli::roff_escape("--dry-run") == "\\-\\-dry\\-run");
    CHECK(house::cli::roff_escape("a\\b") == "a\\eb");
    CHECK(house::cli::roff_escape(".hidden") == "\\&.hidden");
    CHECK(house::cli::roff_escape("x.y") == "x.y");
}

TEST_CASE(man_page_has_its_sections_commands_and_exit_codes) {
    const std::string page{house::cli::render_man_page(sample())};
    for (const char* const section : {".SH NAME", ".SH SYNOPSIS", ".SH DESCRIPTION", ".SH COMMANDS", ".SH EXIT STATUS",
                                      ".SH FILES", ".SH SAFETY", ".SH SEE ALSO"}) {
        CHECK(has(page, section));
    }
    CHECK(has(page, "\\fBexplore\\fR [PATH] [\\-\\-depth=N] [\\-\\-json]"));
    CHECK(has(page, "\\fBcheck\\-space\\fR"));
    CHECK(has(page, "\\fBhelp\\fR"));
    CHECK(has(page, "Housewerk 1.2.3"));
    CHECK(has(page, "history.jsonl"));
    CHECK(has(page, ".TP\n.B 4\n"));
}

TEST_CASE(bash_completion_names_commands_options_and_choices) {
    const std::string script{house::cli::render_bash_completion(sample())};
    CHECK(has(script, "complete -F _housewerk housewerk"));
    CHECK(has(script, "'help explore check-space schedule'"));
    CHECK(has(script, "opts=(--depth= --json)"));
    CHECK(has(script, "check-space:--notify)"));
    CHECK(has(script, "'auto log none'"));
    CHECK(has(script, "check-space:--mount)"));
    CHECK(has(script, "words=(show set remove)"));
}

TEST_CASE(zsh_completion_names_commands_and_options) {
    const std::string script{house::cli::render_zsh_completion(sample())};
    CHECK(has(script, "#compdef housewerk"));
    CHECK(has(script, "'explore:Shows what fills a folder'"));
    CHECK(has(script, "'--depth=-:value:'"));
    CHECK(has(script, "'--notify=-:value:(auto log none)'"));
    CHECK(has(script, "'*:path:_files'"));
    CHECK(has(script, "'check-space:Warns when it'\\''s low'"));
}

TEST_CASE(fish_completion_names_commands_and_options) {
    const std::string script{house::cli::render_fish_completion(sample())};
    CHECK(has(script, "-a 'explore' -d 'Shows what fills a folder'"));
    CHECK(has(script, "-n '__fish_seen_subcommand_from explore' -l depth -x"));
    CHECK(has(script, "-l notify -x -a 'auto log none'"));
    CHECK(has(script, "-d 'Warns when it\\'s low'"));
    CHECK(has(script, "-a 'show set remove'"));
}
