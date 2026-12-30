// The built-in handlers, on real files in the test's own temporary folder.

#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "core/clock.hpp"
#include "core/engine/cleaner.hpp"
#include "core/engine/planner.hpp"
#include "core/engine/scan.hpp"
#include "core/handlers/builtin.hpp"
#include "core/handlers/command_json_probe.hpp"
#include "core/handlers/resolve.hpp"
#include "core/model/item_builder.hpp"
#include "core/store/atomic_file.hpp"
#include "platform/environment.hpp"
#include "platform/fs_delete.hpp"
#include "platform/mounts.hpp"
#include "platform/users.hpp"
#include "takt/core/status.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::EngineContext;
using house::core::Group;
using house::core::Item;
using house::core::ItemBuilder;
using house::core::Measurement;
using house::core::MeasureState;
using house::core::Registries;

namespace {

[[nodiscard]] bool make_file(const std::string& path, const std::size_t size) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    for (std::size_t index{0U}; ok && (index < size); ++index) {
        ok = std::fputc('x', stream) != EOF;
    }
    return (stream != nullptr) && (std::fclose(stream) == 0) && ok;
}

[[nodiscard]] bool exists(const std::string& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

[[nodiscard]] bool set_mtime(const std::string& path, const std::int64_t seconds) {
    const std::array<struct timeval, 2U> times{{{static_cast<time_t>(seconds), 0}, {static_cast<time_t>(seconds), 0}}};
    return ::utimes(path.c_str(), times.data()) == 0;
}

/// A home in the temporary folder, this process's identity and account, the built-in handlers.
struct Rig final {
    test::TempDirectory folder;
    std::string home;
    Registries registries;
    house::core::CatalogContext catalog;
    EngineContext context;

    Rig() {
        const house::Expected<std::string> real{house::platform::real_path_of(folder.path() + "/x")};
        CHECK(real.has_value());
        home = real.value().substr(0U, real.value().size() - 2U);
        CHECK(house::core::register_builtin_handlers(registries) == takt::Status::kOk);
        catalog.identity = house::platform::current_identity();
        house::core::TargetUser user{};
        user.account.name = "tester";
        user.account.uid = catalog.identity.effective_uid;
        user.account.home = home;
        house::Expected<house::platform::UserEnvironment> environment{
            house::platform::make_user_environment("tester", home, house::platform::Variables{}, "")};
        CHECK(environment.has_value());
        user.environment = environment.take();
        catalog.users.push_back(std::move(user));
        house::Expected<std::vector<house::platform::Mount>> mounts{
            house::platform::read_mounts(house::platform::SystemRoots{})};
        CHECK(mounts.has_value());
        catalog.mounts = mounts.take();
        context.catalog = &catalog;
        context.now_unix = house::core::wall_now();
    }

    [[nodiscard]] Item owned(ItemBuilder builder) const {
        house::core::ItemOwner owner{};
        owner.user = "tester";
        owner.uid = catalog.identity.effective_uid;
        owner.home = home;
        return builder.owned_by(std::move(owner)).take();
    }
};

}  // namespace

TEST_CASE(builtin_handlers_are_registered) {
    Registries registries{};
    CHECK(house::core::register_builtin_handlers(registries) == takt::Status::kOk);
    CHECK(registries.actions.find("delete") != nullptr);
    CHECK(registries.actions.find("delete-contents") != nullptr);
    CHECK(registries.actions.find("run") != nullptr);
    CHECK(registries.actions.find("trash-empty") != nullptr);
    CHECK(registries.probes.find("size") != nullptr);
    CHECK(registries.probes.find("trash") != nullptr);
    CHECK(registries.probes.find("command-json") != nullptr);
    CHECK(house::core::register_builtin_handlers(registries) == takt::Status::kAlreadyExists);
}

TEST_CASE(delete_actions_validate_their_items) {
    const Rig rig{};
    const house::core::ActionHandler* const remove_handler{rig.registries.actions.find("delete")};
    REQUIRE(remove_handler != nullptr);
    const house::core::ActionHandler& remove{*remove_handler};
    CHECK(remove.validate(ItemBuilder{"a.b", "A", Group::kSafe}.path("~/x").take()) == takt::Status::kOk);
    CHECK(remove.validate(ItemBuilder{"a.b", "A", Group::kSafe}.path("${XDG_CACHE_HOME}/x").take()) ==
          takt::Status::kOk);
    CHECK(remove.validate(ItemBuilder{"a.b", "A", Group::kSafe}.take()) == takt::Status::kInvalidArgument);
    CHECK(remove.validate(ItemBuilder{"a.b", "A", Group::kSafe}.path("relative").take()) ==
          takt::Status::kInvalidArgument);
    CHECK(remove.validate(ItemBuilder{"a.b", "A", Group::kSafe}.path("/x").action_parameter("k", "v").take()) ==
          takt::Status::kInvalidArgument);
}

TEST_CASE(resolve_expands_for_the_owner_matches_and_keeps_the_newest) {
    const Rig rig{};
    REQUIRE(::mkdir((rig.home + "/logs").c_str(), 0700) == 0);
    for (int index{1}; index <= 4; ++index) {
        const std::string file{rig.home + "/logs/app." + std::to_string(index) + ".log"};
        REQUIRE(make_file(file, 10U));
        REQUIRE(set_mtime(file, 1000000 + index));
    }
    const Item item{rig.owned(ItemBuilder{"t.logs", "Logs", Group::kSafe}
                                  .action("delete")
                                  .path("~/logs/*.log")
                                  .path("$UNSET/x")
                                  .path("~/missing/*")
                                  .keep_newest(2U))};
    const house::core::ResolvedPaths resolved{house::core::resolve_paths(item, rig.context)};
    CHECK(!resolved.errors);
    REQUIRE(resolved.matches.size() == 2U);
    CHECK(resolved.matches[0] == rig.home + "/logs/app.2.log");
    CHECK(resolved.matches[1] == rig.home + "/logs/app.1.log");
    REQUIRE(resolved.skipped.size() == 2U);
    CHECK(resolved.skipped[0].reason == house::core::SkipReason::kKeptNewest);
    CHECK(resolved.skipped[0].path == rig.home + "/logs/app.4.log");

    // An owner who is not among the run's users: nothing is resolved.
    Item stranger{item};
    stranger.owner.uid = 4242U;
    CHECK(house::core::resolve_paths(stranger, rig.context).errors);
}

TEST_CASE(size_probe_measures_and_reports_absent_items) {
    const Rig rig{};
    REQUIRE(::mkdir((rig.home + "/.cache").c_str(), 0700) == 0);
    REQUIRE(::mkdir((rig.home + "/.cache/thumbnails").c_str(), 0700) == 0);
    REQUIRE(make_file(rig.home + "/.cache/thumbnails/a.png", 9000U));
    const house::core::ProbeHandler* const size_handler{rig.registries.probes.find("size")};
    REQUIRE(size_handler != nullptr);
    const house::core::ProbeHandler& size{*size_handler};
    const Item item{rig.owned(ItemBuilder{"t.thumbs", "Thumbnails", Group::kSafe}
                                  .action("delete-contents")
                                  .probe("size")
                                  .path("${XDG_CACHE_HOME}/thumbnails"))};
    CHECK(size.validate(item) == takt::Status::kOk);
    const Measurement measurement{size.measure(item, rig.context)};
    CHECK(measurement.state == MeasureState::kMeasured);
    CHECK(measurement.files == 1U);
    CHECK(measurement.bytes >= 9000U);
    CHECK(measurement.device != 0U);
    CHECK(size.lane(item, rig.context) == "fs:" + std::to_string(measurement.device));

    const Item absent{rig.owned(
        ItemBuilder{"t.absent", "Absent", Group::kSafe}.action("delete").probe("size").path("~/no/such/folder"))};
    CHECK(size.measure(absent, rig.context).state == MeasureState::kAbsent);
    // The lane of a missing path is still its file system's (its existing parent's).
    CHECK(size.lane(absent, rig.context) == "fs:" + std::to_string(measurement.device));
}

TEST_CASE(run_action_plans_the_full_command_line) {
    const Rig rig{};
    const house::core::ActionHandler* const run_handler{rig.registries.actions.find("run")};
    REQUIRE(run_handler != nullptr);
    const house::core::ActionHandler& run{*run_handler};
    const Item item{ItemBuilder{"t.run", "Run", Group::kSafe}
                        .action("run")
                        .action_list("command", {"sh", "-c", "exit 0"})
                        .action_parameter("timeout", "30")
                        .action_parameter("interruptible", "false")
                        .take()};
    CHECK(run.validate(item) == takt::Status::kOk);
    const house::Expected<house::core::ItemPlan> plan{run.plan(item, rig.context)};
    REQUIRE(plan.has_value());
    REQUIRE(plan.value().commands.size() == 1U);
    const house::core::PlannedCommand& command{plan.value().commands[0]};
    CHECK(command.arguments.front().front() == '/');
    CHECK(command.arguments.size() == 3U);
    CHECK(command.timeout_seconds == 30U);
    CHECK(!command.interruptible);
    CHECK(command.description == "Run");

    Item missing{item};
    missing.action.parameters.set_list("command", {"no-such-program-housewerk"});
    CHECK(run.plan(missing, rig.context).status() == takt::Status::kNotFound);
    Item bad{item};
    bad.action.parameters.set("timeout", "0");
    CHECK(run.validate(bad) == takt::Status::kInvalidArgument);
    bad.action.parameters.set("timeout", "ten");
    CHECK(run.validate(bad) == takt::Status::kInvalidArgument);
    Item unknown{item};
    unknown.action.parameters.set("shell", "yes");
    CHECK(run.validate(unknown) == takt::Status::kInvalidArgument);
}

TEST_CASE(json_numbers_are_read_at_dotted_keys) {
    const std::string json{R"({"pkgs": {"total_size": 100, "other": [1, {"x": 2}]}, "tarballs": {"total_size": 23},
                               "deep": {"a": {"b": {"c": 7}}}, "text": "no"})"};
    std::uint64_t value{0U};
    CHECK(house::core::read_json_number_at(json, "pkgs.total_size", value) == takt::Status::kOk);
    CHECK(value == 100U);
    CHECK(house::core::read_json_number_at(json, "tarballs.total_size", value) == takt::Status::kOk);
    CHECK(value == 23U);
    CHECK(house::core::read_json_number_at(json, "deep.a.b.c", value) == takt::Status::kOk);
    CHECK(value == 7U);
    CHECK(house::core::read_json_number_at(json, "pkgs.missing", value) == takt::Status::kNotFound);
    CHECK(house::core::read_json_number_at(json, "text", value) == takt::Status::kInvalidArgument);
    CHECK(house::core::read_json_number_at(json, "text.x", value) != takt::Status::kOk);
    CHECK(house::core::read_json_number_at("[1]", "a", value) == takt::Status::kInvalidArgument);
}

TEST_CASE(command_json_probe_sums_what_a_program_reports) {
    const Rig rig{};
    const house::core::ProbeHandler* const probe_handler{rig.registries.probes.find("command-json")};
    REQUIRE(probe_handler != nullptr);
    const house::core::ProbeHandler& probe{*probe_handler};
    const Item item{ItemBuilder{"t.conda", "Conda", Group::kDeveloper}
                        .action("run")
                        .action_list("command", {"true"})
                        .probe("command-json")
                        .probe_list("command", {"sh", "-c", R"(echo '{"a": {"b": 12}, "c": 30}')"})
                        .probe_list("keys", {"a.b", "c"})
                        .take()};
    CHECK(probe.validate(item) == takt::Status::kOk);
    const Measurement measurement{probe.measure(item, rig.context)};
    CHECK(measurement.state == MeasureState::kMeasured);
    CHECK(measurement.bytes == 42U);

    Item lacking{item};
    lacking.probe.parameters.set_list("keys", {"a.b", "missing"});
    const Measurement partial{probe.measure(lacking, rig.context)};
    CHECK(partial.state == MeasureState::kPartial);
    CHECK(partial.bytes == 12U);

    Item failing{item};
    failing.probe.parameters.set_list("command", {"sh", "-c", "exit 1"});
    CHECK(probe.measure(failing, rig.context).state == MeasureState::kFailed);
    Item absent{item};
    absent.probe.parameters.set_list("command", {"no-such-program-housewerk"});
    CHECK(probe.measure(absent, rig.context).state == MeasureState::kAbsent);

    Item bad_key{item};
    bad_key.probe.parameters.set_list("keys", {"a..b"});
    CHECK(probe.validate(bad_key) == takt::Status::kInvalidArgument);
}

TEST_CASE(builtin_handlers_scan_plan_and_clean_end_to_end) {
    const Rig rig{};
    REQUIRE(::mkdir((rig.home + "/.cache").c_str(), 0700) == 0);
    REQUIRE(::mkdir((rig.home + "/.cache/thumbnails").c_str(), 0700) == 0);
    REQUIRE(::mkdir((rig.home + "/.cache/thumbnails/large").c_str(), 0700) == 0);
    REQUIRE(make_file(rig.home + "/.cache/thumbnails/large/a.png", 9000U));
    REQUIRE(make_file(rig.home + "/.cache/other.bin", 100U));
    const std::vector<Item> items{rig.owned(ItemBuilder{"user.cache.thumbnails", "Thumbnails", Group::kSafe}
                                                .action("delete-contents")
                                                .probe("size")
                                                .path("${XDG_CACHE_HOME}/thumbnails"))};

    const house::core::ScanResult scanned{
        house::core::scan(items, rig.registries, rig.context, house::core::ScanOptions{}, nullptr)};
    REQUIRE(scanned.measurements.size() == 1U);
    CHECK(scanned.measurements[0].state == MeasureState::kMeasured);

    house::core::GuardInputs inputs{};
    inputs.mounts = rig.catalog.mounts;
    inputs.users = rig.catalog.users;
    const house::core::Guards guards{std::move(inputs)};
    const house::Expected<house::core::Plan> plan{house::core::make_plan(
        items, std::vector<std::size_t>{0U}, rig.registries, guards, rig.context, house::core::PlanOptions{})};
    REQUIRE(plan.has_value());
    REQUIRE(plan.value().items[0].roots.size() == 1U);
    CHECK(plan.value().items[0].estimated_bytes == scanned.measurements[0].bytes);

    house::core::Summary summary{};
    REQUIRE(house::core::clean(plan.value(), items, rig.registries, guards, rig.context, house::core::CleanOptions{},
                               summary) == takt::Status::kOk);
    CHECK(summary.items[0].outcome == house::core::Outcome::kCleaned);
    CHECK(exists(rig.home + "/.cache/thumbnails"));
    CHECK(!exists(rig.home + "/.cache/thumbnails/large"));
    CHECK(exists(rig.home + "/.cache/other.bin"));
}

namespace {

/// Replaces the machine's mounts with one fake mount at @p top, so that no trash of the real machine is ever found,
/// measured or emptied by a test. @return the real mounts, which the guards need.
[[nodiscard]] std::vector<house::platform::Mount> fake_mounts(Rig& rig, const std::string& top) {
    std::vector<house::platform::Mount> real{std::move(rig.catalog.mounts)};
    house::platform::Mount mount{};
    mount.mount_point = top;
    mount.root = "/";
    mount.kind = house::platform::FsKind::kLocal;
    const takt::Result<std::uint64_t> device{house::platform::device_of(top)};
    CHECK(device.has_value());
    mount.device = device.value_or(0U);
    rig.catalog.mounts = {mount};
    return real;
}

/// Makes @p path and the folders above it that are missing.
[[nodiscard]] bool make_folders(const std::string& path) {
    bool ok{true};
    std::size_t at{1U};
    while (ok && (at != std::string::npos)) {
        at = path.find('/', at);
        const std::string part{path.substr(0U, at)};
        ok = (::mkdir(part.c_str(), 0700) == 0) || (errno == EEXIST);
        if (at != std::string::npos) {
            ++at;
        }
    }
    return ok;
}

}  // namespace

TEST_CASE(trash_probe_and_empty_action_work_on_the_trashes_of_the_owner) {
    Rig rig{};
    const std::string top{rig.home + "/top"};
    REQUIRE(make_folders(top));
    const std::vector<house::platform::Mount> real_mounts{fake_mounts(rig, top)};
    const house::core::ProbeHandler* const probe{rig.registries.probes.find("trash")};
    const house::core::ActionHandler* const action{rig.registries.actions.find("trash-empty")};
    REQUIRE((probe != nullptr) && (action != nullptr));
    const Item item{
        rig.owned(ItemBuilder{"personal.trash", "Trash", Group::kPersonal}.action("trash-empty").probe("trash"))};
    CHECK(probe->validate(item) == takt::Status::kOk);
    CHECK(action->validate(item) == takt::Status::kOk);
    CHECK(action->validate(rig.owned(ItemBuilder{"a.b", "A", Group::kPersonal}.action("trash-empty").path("~/x"))) ==
          takt::Status::kInvalidArgument);
    CHECK(probe->validate(rig.owned(ItemBuilder{"a.b", "A", Group::kPersonal}.probe("trash").probe_parameter(
              "k", "v"))) == takt::Status::kInvalidArgument);

    // No trash anywhere yet.
    CHECK(probe->measure(item, rig.context).state == MeasureState::kAbsent);
    const house::Expected<house::core::ItemPlan> nothing{action->plan(item, rig.context)};
    REQUIRE(nothing.has_value());
    CHECK(!nothing.value().has_work());

    const std::string home_trash{rig.home + "/.local/share/Trash"};
    const std::string own_trash{top + "/.Trash-" + std::to_string(rig.catalog.identity.effective_uid)};
    REQUIRE(make_folders(home_trash + "/files/dir"));
    REQUIRE(make_folders(home_trash + "/info"));
    REQUIRE(make_folders(own_trash + "/files"));
    REQUIRE(make_folders(own_trash + "/info"));
    REQUIRE(make_file(home_trash + "/files/a.bin", 5000U));
    REQUIRE(make_file(home_trash + "/files/dir/b.bin", 3000U));
    REQUIRE(make_file(home_trash + "/info/a.bin.trashinfo", 60U));
    REQUIRE(make_file(home_trash + "/directorysizes", 20U));
    REQUIRE(make_file(own_trash + "/files/x.bin", 4000U));
    REQUIRE(make_file(own_trash + "/info/x.bin.trashinfo", 60U));
    REQUIRE(make_file(rig.home + "/keep.bin", 70U));

    const house::core::Measurement measured{probe->measure(item, rig.context)};
    CHECK(measured.state == MeasureState::kMeasured);
    CHECK(measured.files == 3U);
    CHECK(measured.bytes >= 12000U);
    CHECK(measured.device != 0U);

    house::core::GuardInputs inputs{};
    inputs.mounts = real_mounts;
    inputs.users = rig.catalog.users;
    const house::core::Guards guards{std::move(inputs)};
    const std::vector<Item> items{item};
    const house::Expected<house::core::Plan> plan{house::core::make_plan(
        items, std::vector<std::size_t>{0U}, rig.registries, guards, rig.context, house::core::PlanOptions{})};
    REQUIRE(plan.has_value());
    CHECK(plan.value().items[0].skipped.empty());
    CHECK(plan.value().items[0].roots.size() == 5U);  // files and info of two trashes, and directorysizes
    CHECK(exists(home_trash + "/files/a.bin"));       // planning changes nothing

    house::core::Summary summary{};
    REQUIRE(house::core::clean(plan.value(), items, rig.registries, guards, rig.context, house::core::CleanOptions{},
                               summary) == takt::Status::kOk);
    CHECK(summary.items[0].outcome == house::core::Outcome::kCleaned);
    CHECK(summary.items[0].removed_bytes >= 12000U);
    CHECK(!exists(home_trash + "/files/a.bin"));
    CHECK(!exists(home_trash + "/files/dir"));
    CHECK(!exists(home_trash + "/info/a.bin.trashinfo"));
    CHECK(!exists(home_trash + "/directorysizes"));
    CHECK(!exists(own_trash + "/files/x.bin"));
    CHECK(!exists(own_trash + "/info/x.bin.trashinfo"));
    CHECK(exists(home_trash + "/files"));  // the folders stay, so the trash still works
    CHECK(exists(home_trash + "/info"));
    CHECK(exists(own_trash + "/files"));
    CHECK(exists(rig.home + "/keep.bin"));
    CHECK(probe->measure(item, rig.context).files == 0U);
}

TEST_CASE(a_plan_that_uses_the_trash_moves_recyclable_roots_and_keeps_the_rest_deleted) {
    Rig rig{};
    const std::string top{rig.home + "/top"};
    REQUIRE(make_folders(top));
    const std::vector<house::platform::Mount> real_mounts{fake_mounts(rig, top)};
    REQUIRE(make_folders(rig.home + "/old"));
    REQUIRE(make_file(rig.home + "/old/f.bin", 6000U));
    REQUIRE(make_folders(rig.home + "/cache"));
    REQUIRE(make_file(rig.home + "/cache/c.bin", 100U));
    REQUIRE(make_folders(rig.home + "/aged"));
    REQUIRE(make_file(rig.home + "/aged/a.bin", 100U));
    Item aged{rig.owned(
        ItemBuilder{"t.aged", "Aged", Group::kPersonal}.action("delete").probe("size").path("~/aged").recyclable(
            true))};
    aged.min_age_days = 1U;
    const std::vector<Item> items{
        rig.owned(ItemBuilder{"t.old", "Old", Group::kPersonal}.action("delete").probe("size").path("~/old").recyclable(
            true)),
        rig.owned(ItemBuilder{"t.cache", "Cache", Group::kSafe}.action("delete").probe("size").path("~/cache")), aged};

    house::core::GuardInputs inputs{};
    inputs.mounts = real_mounts;
    inputs.users = rig.catalog.users;
    const house::core::Guards guards{std::move(inputs)};
    house::core::PlanOptions options{};
    options.use_trash = true;
    const house::Expected<house::core::Plan> plan{house::core::make_plan(items, std::vector<std::size_t>{0U, 1U, 2U},
                                                                         rig.registries, guards, rig.context, options)};
    REQUIRE(plan.has_value());
    REQUIRE(plan.value().items[0].roots.size() == 1U);
    CHECK(plan.value().items[0].roots[0].action == house::core::RootAction::kTrash);
    REQUIRE(plan.value().items[1].roots.size() == 1U);
    CHECK(plan.value().items[1].roots[0].action == house::core::RootAction::kDelete);
    CHECK(plan.value().items[2].roots.empty());
    REQUIRE(plan.value().items[2].skipped.size() == 1U);
    CHECK(plan.value().items[2].skipped[0].reason == house::core::SkipReason::kNotPermitted);

    house::core::Summary summary{};
    REQUIRE(house::core::clean(plan.value(), items, rig.registries, guards, rig.context, house::core::CleanOptions{},
                               summary) == takt::Status::kOk);
    const std::string trash{rig.home + "/.local/share/Trash"};
    CHECK(!exists(rig.home + "/old"));
    CHECK(exists(trash + "/files/old/f.bin"));
    CHECK(exists(trash + "/info/old.trashinfo"));
    CHECK(!exists(rig.home + "/cache"));
    CHECK(!exists(trash + "/files/cache"));
    CHECK(exists(rig.home + "/aged/a.bin"));
    bool found{false};
    for (const house::core::ItemResult& result : summary.items) {
        if (result.item_id.rfind("t.old", 0U) == 0U) {
            found = true;
            CHECK(result.outcome == house::core::Outcome::kCleaned);
            CHECK(result.removed_bytes >= 6000U);
            CHECK(result.message.find("moved to the trash") != std::string::npos);
        }
    }
    CHECK(found);

    // Without the option the same recyclable item is deleted.
    REQUIRE(make_folders(rig.home + "/again"));
    REQUIRE(make_file(rig.home + "/again/f.bin", 10U));
    const std::vector<Item> again{rig.owned(
        ItemBuilder{"t.again", "Again", Group::kPersonal}.action("delete").probe("size").path("~/again").recyclable(
            true))};
    const house::Expected<house::core::Plan> plain{house::core::make_plan(
        again, std::vector<std::size_t>{0U}, rig.registries, guards, rig.context, house::core::PlanOptions{})};
    REQUIRE(plain.has_value());
    REQUIRE(plain.value().items[0].roots.size() == 1U);
    CHECK(plain.value().items[0].roots[0].action == house::core::RootAction::kDelete);
}

TEST_CASE(an_item_that_trashes_first_goes_to_the_trash_unless_the_plan_says_no_trash) {
    Rig rig{};
    const std::string top{rig.home + "/top"};
    REQUIRE(make_folders(top));
    const std::vector<house::platform::Mount> real_mounts{fake_mounts(rig, top)};
    REQUIRE(make_file(rig.home + "/picked.bin", 100U));
    const std::vector<Item> items{rig.owned(ItemBuilder{"t.picked", "Picked", Group::kPersonal}
                                                .action("delete")
                                                .probe("size")
                                                .path("~/picked.bin")
                                                .trash_first())};
    CHECK(items[0].recyclable);
    house::core::GuardInputs inputs{};
    inputs.mounts = real_mounts;
    inputs.users = rig.catalog.users;
    const house::core::Guards guards{std::move(inputs)};
    const house::Expected<house::core::Plan> trashed{house::core::make_plan(
        items, std::vector<std::size_t>{0U}, rig.registries, guards, rig.context, house::core::PlanOptions{})};
    REQUIRE(trashed.has_value());
    REQUIRE(trashed.value().items[0].roots.size() == 1U);
    CHECK(trashed.value().items[0].roots[0].action == house::core::RootAction::kTrash);
    house::core::PlanOptions for_good{};
    for_good.no_trash = true;
    const house::Expected<house::core::Plan> deleted{
        house::core::make_plan(items, std::vector<std::size_t>{0U}, rig.registries, guards, rig.context, for_good)};
    REQUIRE(deleted.has_value());
    REQUIRE(deleted.value().items[0].roots.size() == 1U);
    CHECK(deleted.value().items[0].roots[0].action == house::core::RootAction::kDelete);
}

TEST_CASE(delete_action_skips_names_and_other_owners) {
    const Rig rig{};
    for (const char* const name : {"/shared", "/shared/mine", "/shared/systemd-private-abc", "/shared/tmux-1000"}) {
        REQUIRE(::mkdir((rig.home + name).c_str(), 0700) == 0);
    }
    house::core::ItemBuilder builder{"t.tmp", "Old temporary files", Group::kSafe};
    builder.action("delete").probe("size").path(rig.home + "/shared/*");
    builder.action_list("skip", {"systemd-private-*", "tmux-*"}).action_parameter("keep-special", "true");
    builder.action_parameter("owner-only", "true");
    const Item mine{rig.owned(std::move(builder))};
    const house::core::ActionHandler* const remove{rig.registries.actions.find("delete")};
    REQUIRE(remove != nullptr);
    CHECK(remove->validate(mine) == takt::Status::kOk);

    const house::Expected<house::core::ItemPlan> plan{remove->plan(mine, rig.context)};
    REQUIRE(plan.has_value());
    REQUIRE(plan.value().roots.size() == 1U);
    CHECK(plan.value().roots[0].path == rig.home + "/shared/mine");
    CHECK(plan.value().keep_special);

    // Someone else's item over the same folder: none of these entries is theirs.
    Item theirs{mine};
    theirs.owner.uid += 1U;
    house::core::CatalogContext other_catalog{rig.catalog};
    other_catalog.users.front().account.uid = theirs.owner.uid;
    house::core::EngineContext other{rig.context};
    other.catalog = &other_catalog;
    const house::Expected<house::core::ItemPlan> none{remove->plan(theirs, other)};
    REQUIRE(none.has_value());
    CHECK(none.value().roots.empty());

    // The probe agrees with the plan.
    const house::core::ProbeHandler* const size{rig.registries.probes.find("size")};
    REQUIRE(size != nullptr);
    CHECK(size->measure(theirs, other).state == MeasureState::kAbsent);

    // owner-only on a system item, or a flag that is not true/false, is refused.
    Item system_item{mine};
    system_item.scope = house::core::Scope::kSystem;
    CHECK(remove->validate(system_item) == takt::Status::kInvalidArgument);
    Item bad_flag{mine};
    bad_flag.action.parameters.set("keep-special", "yes");
    CHECK(remove->validate(bad_flag) == takt::Status::kInvalidArgument);
}

TEST_CASE(config_edit_sets_a_limit_only_where_needed) {
    const Rig rig{};
    for (const char* const name : {"/.config", "/.config/Code", "/.config/Code/User", "/.config/VSCodium",
                                   "/.config/VSCodium/User", "/.config/Cursor", "/.config/Cursor/User"}) {
        REQUIRE(::mkdir((rig.home + name).c_str(), 0700) == 0);
    }
    const std::string code{rig.home + "/.config/Code/User/settings.json"};
    const std::string codium{rig.home + "/.config/VSCodium/User/settings.json"};
    const std::string cursor{rig.home + "/.config/Cursor/User/settings.json"};
    std::FILE* stream{std::fopen(code.c_str(), "w")};
    REQUIRE(stream != nullptr);
    CHECK(std::fputs("{\n    // mine\n    \"editor.fontSize\": 14,\n}\n", stream) >= 0);
    CHECK(std::fclose(stream) == 0);
    stream = std::fopen(codium.c_str(), "w");
    REQUIRE(stream != nullptr);
    CHECK(std::fputs("{\"C_Cpp.intelliSenseCacheSize\": 512}", stream) >= 0);  // smaller: kept
    CHECK(std::fclose(stream) == 0);
    REQUIRE(::symlink(code.c_str(), cursor.c_str()) == 0);  // a link: refused, never replaced
    REQUIRE(::chmod(code.c_str(), 0640) == 0);

    house::core::ItemBuilder builder{"t.limit", "Limit", Group::kSafe};
    builder.action("config-edit")
        .action_list("files",
                     {"${XDG_CONFIG_HOME}/Code/User/settings.json", "${XDG_CONFIG_HOME}/VSCodium/User/settings.json",
                      "${XDG_CONFIG_HOME}/Cursor/User/settings.json"})
        .action_parameter("key", "C_Cpp.intelliSenseCacheSize")
        .action_parameter("value", "1024")
        .action_parameter("when", "missing-or-greater")
        .probe("size")
        .path("${XDG_CACHE_HOME}/vscode-cpptools");
    const Item item{rig.owned(std::move(builder))};
    const house::core::ActionHandler* const edit{rig.registries.actions.find("config-edit")};
    REQUIRE(edit != nullptr);
    CHECK(edit->validate(item) == takt::Status::kOk);

    const house::Expected<house::core::ItemPlan> plan{edit->plan(item, rig.context)};
    REQUIRE(plan.has_value());
    REQUIRE(plan.value().edits.size() == 1U);
    CHECK(plan.value().edits[0].path == code);
    REQUIRE(plan.value().skipped.size() == 1U);
    CHECK(plan.value().skipped[0].path == cursor);

    house::core::GuardInputs inputs{};
    inputs.mounts = rig.catalog.mounts;
    inputs.users = rig.catalog.users;
    const house::core::Guards guards{std::move(inputs)};
    const house::core::ItemResult result{house::core::carry_out(plan.value(), &item, guards, rig.context)};
    CHECK(result.outcome == house::core::Outcome::kCleaned);
    const house::Expected<std::string> written{house::core::read_small_file(code, 4096U)};
    REQUIRE(written.has_value());
    CHECK(written.value() ==
          "{\n    // mine\n    \"editor.fontSize\": 14,\n    \"C_Cpp.intelliSenseCacheSize\": 1024\n}\n");
    struct stat info{};
    REQUIRE(::lstat(code.c_str(), &info) == 0);
    CHECK((info.st_mode & 07777U) == 0640U);
    REQUIRE(::lstat(cursor.c_str(), &info) == 0);
    CHECK(S_ISLNK(info.st_mode));

    // Planned again: nothing left to do.
    const house::Expected<house::core::ItemPlan> again{edit->plan(item, rig.context)};
    REQUIRE(again.has_value());
    CHECK(again.value().edits.empty());

    Item bad{item};
    bad.action.parameters.set("value", "\"text\"");
    CHECK(edit->validate(bad) == takt::Status::kInvalidArgument);
}
