// The system snapshot before a clean: finding the tool and running it, with fake tools (scripts in the test's own
// temporary folder, found through the search path). No real snapshot is ever taken.

#include <sys/stat.h>

#include <cstdio>
#include <string>
#include <vector>

#include "core/engine/snapshot.hpp"
#include "takt/core/status.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::SnapshotTool;

namespace {

[[nodiscard]] bool write_script(const std::string& path, const std::string& body) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const std::string text{"#!/bin/sh\n" + body};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written && (::chmod(path.c_str(), 0700) == 0);
}

}  // namespace

TEST_CASE(snapshot_tool_is_snapper_with_root_else_timeshift) {
    const test::TempDirectory folder{};
    const std::string& bin{folder.path()};
    CHECK(house::core::find_snapshot_tool(bin).tool == SnapshotTool::kNone);

    REQUIRE(write_script(bin + "/timeshift", "exit 0\n"));
    CHECK(house::core::find_snapshot_tool(bin).tool == SnapshotTool::kTimeshift);

    // snapper managing only /home is not a system snapshot: Timeshift still wins.
    REQUIRE(write_script(bin + "/snapper", "echo 'Config | Subvolume'\necho 'home   | /home'\n"));
    CHECK(house::core::find_snapshot_tool(bin).tool == SnapshotTool::kTimeshift);

    REQUIRE(write_script(bin + "/snapper", "echo 'Config | Subvolume'\necho 'root   | /'\n"));
    const house::core::SnapshotSetup setup{house::core::find_snapshot_tool(bin)};
    CHECK(setup.tool == SnapshotTool::kSnapper);
    CHECK(setup.program == bin + "/snapper");
    CHECK(house::core::snapshot_command(setup, "before") ==
          (std::vector<std::string>{bin + "/snapper", "--config", "root", "create", "--description", "before",
                                    "--cleanup-algorithm", "number"}));
}

TEST_CASE(snapshot_is_taken_or_its_failure_reported) {
    const test::TempDirectory folder{};
    const std::string marker{folder.path() + "/taken"};
    REQUIRE(write_script(folder.path() + "/timeshift", "[ \"$1\" = --create ] && touch '" + marker + "'\n"));
    const house::core::SnapshotSetup setup{house::core::find_snapshot_tool(folder.path())};
    std::string message{};
    CHECK(house::core::take_snapshot(setup, "before cleaning", message) == takt::Status::kOk);
    struct stat info{};
    CHECK(::stat(marker.c_str(), &info) == 0);

    REQUIRE(write_script(folder.path() + "/timeshift", "echo 'no space for a snapshot' >&2\nexit 1\n"));
    CHECK(house::core::take_snapshot(setup, "before cleaning", message) == takt::Status::kSystemError);
    CHECK(message.find("no space") != std::string::npos);

    CHECK(house::core::take_snapshot(house::core::SnapshotSetup{}, "x", message) == takt::Status::kNotFound);
}

TEST_CASE(snapshot_is_needed_only_when_the_system_is_touched) {
    house::core::Plan plan{};
    house::core::ItemPlan user_item{};
    user_item.item_id = "user.cache.pip@ana";
    user_item.roots.emplace_back();
    house::core::ItemPlan system_skipped{};
    system_skipped.item_id = "system.apt.cache";  // planned, but with nothing to do
    plan.items = {user_item, system_skipped};
    const std::vector<std::string> system_items{"system.apt.cache"};
    CHECK(!house::core::plan_touches_system(plan, system_items));
    plan.items[1].commands.emplace_back();
    CHECK(house::core::plan_touches_system(plan, system_items));
}
