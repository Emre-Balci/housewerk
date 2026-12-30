// What the settings panel checks while the user types: pure functions of text, no window.

#include <string>
#include <vector>

#include "core/handlers/builtin.hpp"
#include "core/registry/registry.hpp"
#include "gui/settings_view.hpp"
#include "platform/environment.hpp"
#include "test_framework.hpp"

using house::gui::check_custom_items;
using house::gui::check_exclusions;
using house::gui::check_project_folder;
using house::gui::Problem;
using house::gui::problem_text;

namespace {

[[nodiscard]] house::platform::UserEnvironment ana() {
    house::Expected<house::platform::UserEnvironment> environment{
        house::platform::make_user_environment("ana", "/home/ana", house::platform::Variables{}, "")};
    CHECK(environment.has_value());
    return environment.take();
}

[[nodiscard]] house::core::Registries registries() {
    house::core::Registries result{};
    CHECK(house::core::register_builtin_handlers(result) == takt::Status::kOk);
    return result;
}

}  // namespace

TEST_CASE(settings_view_exclusions_accepts_what_the_engine_understands) {
    const auto check{check_exclusions("# mine\n\n~/keep\nitem:user.cache.pip\n/var/data/*.bak\n", ana())};
    CHECK(check.valid);
    CHECK(check.entries == 3U);
    CHECK(check.problems.empty());
    CHECK(check_exclusions("", ana()).valid);
}

TEST_CASE(settings_view_exclusions_reports_each_ignored_line_with_its_number) {
    const auto check{check_exclusions("/ok/path\nrelative/path\n\n/a/../b\n", ana())};
    CHECK(!check.valid);
    CHECK(check.entries == 1U);
    REQUIRE(check.problems.size() == 2U);
    CHECK(check.problems[0].line == 2U);
    CHECK(check.problems[0].where == "relative/path");
    CHECK(check.problems[1].line == 4U);
    CHECK(problem_text(check.problems[0]).rfind("line 2 (relative/path): ", 0U) == 0U);
}

TEST_CASE(settings_view_exclusions_refuses_a_text_the_engine_would_not_read) {
    const std::string huge(house::gui::kMaxExclusionsText + 1U, '#');
    CHECK(!check_exclusions(huge, ana()).valid);
}

TEST_CASE(settings_view_custom_items_accepts_a_valid_file) {
    const house::core::Registries handlers{registries()};
    const auto check{check_custom_items(R"({"schema": 1, "items": [
        {"id": "custom.build", "name": "Build", "group": "developer", "action": "delete",
         "paths": ["~/src/x/build"]}]})",
                                        handlers, ana())};
    CHECK(check.valid);
    CHECK(check.entries == 1U);
    CHECK(check_custom_items("{\"schema\": 1, \"items\": []}\n", handlers, ana()).valid);
}

TEST_CASE(settings_view_custom_items_reports_broken_json_and_bad_items) {
    const house::core::Registries handlers{registries()};
    const auto broken{check_custom_items("{\"items\": [", handlers, ana())};
    CHECK(!broken.valid);
    CHECK(!broken.problems.empty());
    CHECK(!check_custom_items("", handlers, ana()).valid);

    const auto bad{check_custom_items(R"({"schema": 1, "items": [
        {"id": "custom.ok", "name": "Ok", "group": "safe", "action": "delete", "paths": ["~/a/b/c"]},
        {"id": "custom.rel", "name": "Relative", "group": "safe", "action": "delete", "paths": ["src/build"]},
        {"id": "custom.ok", "name": "Twice", "group": "safe", "action": "delete", "paths": ["~/a/b/d"]},
        {"id": "custom.shallow", "name": "Shallow", "group": "safe", "action": "delete", "paths": ["~/*"]}]})",
                                      handlers, ana())};
    CHECK(!bad.valid);
    CHECK(bad.entries == 2U);
    bool relative{false};
    bool twice{false};
    bool shallow{false};
    for (const Problem& problem : bad.problems) {
        relative = relative || (problem.where == "custom.rel");
        twice = twice || (problem.where == "custom.ok");
        shallow = shallow || (problem.where == "custom.shallow");
    }
    CHECK(relative);
    CHECK(twice);
    CHECK(shallow);
}

TEST_CASE(settings_view_project_folder_expands_and_refuses) {
    const std::vector<std::string> existing{"/home/ana/work"};
    const auto home{check_project_folder("  ~/projects ", ana(), existing)};
    CHECK(home.problem.empty());
    CHECK(home.path == "/home/ana/projects");
    CHECK(check_project_folder("/srv/code/", ana(), existing).path == "/srv/code");
    CHECK(!check_project_folder("", ana(), existing).problem.empty());
    CHECK(!check_project_folder("projects", ana(), existing).problem.empty());
    CHECK(!check_project_folder("/home/../etc", ana(), existing).problem.empty());
    CHECK(!check_project_folder("/", ana(), existing).problem.empty());
    CHECK(!check_project_folder("/home/*/src", ana(), existing).problem.empty());
    CHECK(check_project_folder("~/work", ana(), existing).problem == "already in the list");
}

TEST_CASE(settings_view_problem_text_names_the_place) {
    CHECK(problem_text(Problem{3U, "foo", "bad"}) == "line 3 (foo): bad");
    CHECK(problem_text(Problem{0U, "custom.x", "bad"}) == "custom.x: bad");
    CHECK(problem_text(Problem{0U, {}, "bad"}) == "bad");
}
