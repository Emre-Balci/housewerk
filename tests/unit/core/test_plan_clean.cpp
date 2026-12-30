// Planning and cleaning on real files in the test's own temporary folder (AGENTS.md: deleting tests never touch
// anything else). Each test checks what must be gone and what must still be there.

#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/clock.hpp"
#include "core/engine/cleaner.hpp"
#include "core/engine/planner.hpp"
#include "core/model/item_builder.hpp"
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
using house::core::ItemPlan;
using house::core::Outcome;
using house::core::Plan;
using house::core::PlanOptions;
using house::core::RootAction;
using house::core::SkipReason;
using house::core::Summary;

namespace {

constexpr std::int64_t kDay{86400};

/// Plans the item's paths literally, with the root action named by its "root" parameter.
class TestAction final : public house::core::ActionHandler {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "test";
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override {
        static_cast<void>(item);
        return takt::Status::kOk;
    }
    [[nodiscard]] house::Expected<ItemPlan> plan(const Item& item, const EngineContext& context) const override {
        static_cast<void>(context);
        ItemPlan plan{};
        const std::string* const root{item.action.parameters.text("root")};
        for (const std::string& path : item.paths) {
            house::core::PlannedRoot planned{};
            planned.path = path;
            planned.bytes = 4096U;
            planned.action = RootAction::kDelete;
            if ((root != nullptr) && (*root == "contents")) {
                planned.action = RootAction::kDeleteContents;
            } else if ((root != nullptr) && (*root == "truncate")) {
                planned.action = RootAction::kTruncate;
            } else {
                // Delete.
            }
            plan.roots.push_back(std::move(planned));
        }
        const std::vector<std::string>* const command{item.action.parameters.list("command")};
        if (command != nullptr) {
            house::core::PlannedCommand planned{};
            planned.arguments = *command;
            planned.timeout_seconds = 10U;
            plan.commands.push_back(std::move(planned));
        }
        return house::Expected<ItemPlan>::success(std::move(plan));
    }
};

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

[[nodiscard]] std::uint64_t size_of(const std::string& path) {
    struct stat info{};
    return (::lstat(path.c_str(), &info) == 0) ? static_cast<std::uint64_t>(info.st_size) : 0U;
}

/// The machine as it is (its mounts, so the temporary folder is on a known file system), this process's identity,
/// and the test action. Paths are the real paths of a temporary folder.
struct Rig final {
    test::TempDirectory folder;
    std::string base;
    house::core::Registries registries{};
    house::core::CatalogContext catalog{};
    std::unique_ptr<house::core::Guards> guards;
    EngineContext context{};

    /// Builds the guards again from @p inputs (with this machine's mounts), for tests whose rules name the folder.
    void reguard(house::core::GuardInputs inputs) {
        house::Expected<std::vector<house::platform::Mount>> mounts{
            house::platform::read_mounts(house::platform::SystemRoots{})};
        CHECK(mounts.has_value());
        inputs.mounts = mounts.take();
        guards = std::make_unique<house::core::Guards>(std::move(inputs));
    }

    Rig() {
        const house::Expected<std::string> real{house::platform::real_path_of(folder.path() + "/x")};
        CHECK(real.has_value());
        base = real.value().substr(0U, real.value().size() - 2U);
        CHECK(registries.actions.add(std::make_unique<TestAction>()) == takt::Status::kOk);
        reguard(house::core::GuardInputs{});
        catalog.identity = house::platform::current_identity();
        context.catalog = &catalog;
        context.now_unix = house::core::wall_now();
    }

    [[nodiscard]] Plan plan(const std::vector<Item>& items, const PlanOptions& options = {}) const {
        std::vector<std::size_t> ticked{};
        for (std::size_t index{0U}; index < items.size(); ++index) {
            ticked.push_back(index);
        }
        house::Expected<Plan> made{house::core::make_plan(items, ticked, registries, *guards, context, options)};
        CHECK(made.has_value());
        return made.take();
    }

    [[nodiscard]] Summary clean(const Plan& plan, const std::vector<Item>& items,
                                const house::core::CleanOptions& options = {}) const {
        Summary summary{};
        CHECK(house::core::clean(plan, items, registries, *guards, context, options, summary) == takt::Status::kOk);
        return summary;
    }
};

[[nodiscard]] Item test_item(const std::string& id, std::vector<std::string> paths, const Group group = Group::kSafe) {
    ItemBuilder builder{id, id, group};
    builder.action("test").probe("size");
    for (std::string& path : paths) {
        builder.path(std::move(path));
    }
    return builder.take();
}

}  // namespace

TEST_CASE(plan_and_clean_delete_what_was_planned_and_nothing_else) {
    const Rig rig{};
    REQUIRE(::mkdir((rig.base + "/cache").c_str(), 0700) == 0);
    REQUIRE(make_file(rig.base + "/cache/a.bin", 5000U));
    REQUIRE(make_file(rig.base + "/keep.bin", 100U));
    const std::vector<Item> items{test_item("t.cache", {rig.base + "/cache"})};

    const Plan plan{rig.plan(items)};
    CHECK(plan.id.size() == 32U);
    CHECK(plan.expires_unix > plan.created_unix);
    REQUIRE(plan.items.size() == 1U);
    REQUIRE(plan.items[0].roots.size() == 1U);
    CHECK(plan.items[0].roots[0].identity.folder);
    CHECK(plan.items[0].roots[0].identity.inode != 0U);
    CHECK(plan.items[0].skipped.empty());
    CHECK(exists(rig.base + "/cache/a.bin"));  // planning changes nothing

    const Summary summary{rig.clean(plan, items)};
    REQUIRE(summary.items.size() == 1U);
    CHECK(summary.items[0].outcome == Outcome::kCleaned);
    CHECK(summary.items[0].files == 1U);
    CHECK(summary.items[0].removed_bytes > 0U);
    CHECK(!exists(rig.base + "/cache"));
    CHECK(size_of(rig.base + "/keep.bin") == 100U);
}

TEST_CASE(clean_contents_keeps_the_folder_and_truncate_keeps_the_file) {
    const Rig rig{};
    REQUIRE(::mkdir((rig.base + "/cache").c_str(), 0700) == 0);
    REQUIRE(make_file(rig.base + "/cache/a.bin", 5000U));
    REQUIRE(make_file(rig.base + "/service.log", 7000U));
    Item contents{test_item("t.contents", {rig.base + "/cache"})};
    contents.action.parameters.set("root", "contents");
    Item truncate{test_item("t.truncate", {rig.base + "/service.log"})};
    truncate.action.parameters.set("root", "truncate");
    const std::vector<Item> items{contents, truncate};

    const Summary summary{rig.clean(rig.plan(items), items)};
    CHECK(summary.items.size() == 2U);
    CHECK(exists(rig.base + "/cache"));
    CHECK(!exists(rig.base + "/cache/a.bin"));
    CHECK(exists(rig.base + "/service.log"));
    CHECK(size_of(rig.base + "/service.log") == 0U);
}

TEST_CASE(plan_refuses_a_root_the_guards_refuse_and_the_wrong_kind_of_entry) {
    Rig rig{};
    house::core::GuardInputs inputs{};
    CHECK(inputs.exclusions.add_path(rig.base + "/kept"));
    rig.reguard(std::move(inputs));
    REQUIRE(::mkdir((rig.base + "/kept").c_str(), 0700) == 0);
    REQUIRE(make_file(rig.base + "/file.bin", 10U));

    Item contents_of_file{test_item("t.file", {rig.base + "/file.bin"})};
    contents_of_file.action.parameters.set("root", "contents");
    const std::vector<Item> items{test_item("t.kept", {rig.base + "/kept"}), contents_of_file,
                                  test_item("t.relative", {"relative/path"}),
                                  test_item("t.gone", {rig.base + "/missing"})};
    const Plan plan{rig.plan(items)};
    REQUIRE(plan.items.size() == 4U);
    REQUIRE(plan.items[0].skipped.size() == 1U);
    CHECK(plan.items[0].skipped[0].reason == SkipReason::kExcluded);
    CHECK(plan.items[0].roots.empty());
    CHECK(plan.items[1].skipped[0].reason == SkipReason::kUnsafePath);
    CHECK(plan.items[2].skipped[0].reason == SkipReason::kUnsafePath);
    CHECK(plan.items[3].skipped[0].reason == SkipReason::kGone);

    const Summary summary{rig.clean(plan, items)};
    for (const house::core::ItemResult& result : summary.items) {
        CHECK(result.outcome == Outcome::kNothingToDo);
    }
    CHECK(exists(rig.base + "/kept"));
    CHECK(exists(rig.base + "/file.bin"));
}

TEST_CASE(clean_leaves_a_root_replaced_since_planning) {
    const Rig rig{};
    REQUIRE(make_file(rig.base + "/old.bin", 10U));
    const std::vector<Item> items{test_item("t.old", {rig.base + "/old.bin"})};
    const Plan plan{rig.plan(items)};
    // Another file takes the name between planning and cleaning.
    REQUIRE(::unlink((rig.base + "/old.bin").c_str()) == 0);
    REQUIRE(make_file(rig.base + "/old.bin", 20U));

    const Summary summary{rig.clean(plan, items)};
    REQUIRE(summary.items.size() == 1U);
    CHECK(summary.items[0].outcome == Outcome::kFailed);
    CHECK(summary.items[0].message.find("replaced") != std::string::npos);
    CHECK(size_of(rig.base + "/old.bin") == 20U);
}

TEST_CASE(age_limit_comes_from_the_item_and_keeps_new_files) {
    Rig rig{};
    REQUIRE(::mkdir((rig.base + "/tmp").c_str(), 0700) == 0);
    REQUIRE(make_file(rig.base + "/tmp/new.bin", 10U));
    Item item{test_item("t.aged", {rig.base + "/tmp"})};
    item.action.parameters.set("root", "contents");
    item.min_age_days = 7U;
    const std::vector<Item> items{item};

    // Now: the file was just made, so it is too new.
    const Plan fresh{rig.plan(items)};
    CHECK(fresh.items[0].min_age_seconds == static_cast<std::uint64_t>(7 * kDay));
    const Summary kept{rig.clean(fresh, items)};
    CHECK(exists(rig.base + "/tmp/new.bin"));
    CHECK(kept.items[0].kept >= 1U);

    // Thirty days later (mtime and ctime cannot be set back, so the clock moves forward instead).
    rig.context.now_unix += 30 * kDay;
    const Plan later{rig.plan(items)};
    static_cast<void>(rig.clean(later, items));
    CHECK(!exists(rig.base + "/tmp/new.bin"));
    CHECK(exists(rig.base + "/tmp"));
}

TEST_CASE(dry_run_and_expired_plans_change_nothing) {
    Rig rig{};
    REQUIRE(make_file(rig.base + "/a.bin", 10U));
    const std::vector<Item> items{test_item("t.a", {rig.base + "/a.bin"})};
    PlanOptions dry{};
    dry.dry_run = true;
    const Summary summary{rig.clean(rig.plan(items, dry), items)};
    CHECK(summary.dry_run);
    CHECK(summary.items[0].outcome == Outcome::kDryRun);
    CHECK(summary.items[0].removed_bytes == 4096U);
    CHECK(exists(rig.base + "/a.bin"));

    const Plan plan{rig.plan(items)};
    rig.context.now_unix = plan.expires_unix + 1;
    Summary unused{};
    CHECK(house::core::clean(plan, items, rig.registries, *rig.guards, rig.context, {}, unused) ==
          takt::Status::kTimeout);
    CHECK(exists(rig.base + "/a.bin"));
}

TEST_CASE(items_are_refused_as_a_whole_by_the_item_rules) {
    Rig rig{};
    house::core::GuardInputs inputs{};
    inputs.policy.allowed_groups = {Group::kSafe,   Group::kDeveloper, Group::kPersonal,
                                    Group::kSystem, Group::kPackages,  Group::kReference};
    rig.reguard(std::move(inputs));
    rig.catalog.identity.effective_uid = 1000U;  // not root, whoever runs the test
    rig.catalog.identity.real_uid = 1000U;
    const std::string path{rig.base + "/x"};

    const Item reference{test_item("t.reference", {path}, Group::kReference)};
    const Item hidden{test_item("t.hidden", {path}, Group::kHidden)};
    const Item system{test_item("t.system", {path}, Group::kSystem)};
    const Item personal{test_item("t.personal", {path}, Group::kPersonal)};
    const Item package{test_item("t.package", {path}, Group::kPackages)};
    const Item named{test_item("t.named", {path}, Group::kPackages)};
    Item other{test_item("t.other", {path})};
    other.has_owner = true;
    other.owner.user = "someone";
    other.owner.uid = 1001U;
    other.owner.home = "/home/someone";
    Item running{test_item("t.running", {path})};
    running.guard_process = {"house_tests"};
    const std::vector<Item> items{reference, hidden, system, personal, package, named, other, running};

    PlanOptions unattended{};
    unattended.interactive = false;
    unattended.named_items = {"t.named"};
    const Plan plan{rig.plan(items, unattended)};
    REQUIRE(plan.items.size() == 8U);
    CHECK(plan.items[0].skipped[0].reason == SkipReason::kNotPermitted);  // reference: never cleaned
    CHECK(plan.items[1].skipped[0].reason == SkipReason::kPolicy);        // hidden: not allowed on this machine
    CHECK(plan.items[2].skipped[0].reason == SkipReason::kNotPermitted);  // system: not unattended by default
    CHECK(plan.items[3].skipped[0].reason == SkipReason::kNotPermitted);  // personal: not unattended by default
    CHECK(plan.items[4].skipped[0].reason == SkipReason::kNotPermitted);  // a package not named
    CHECK(plan.items[5].skipped[0].reason == SkipReason::kGone);          // named: planned; its path is missing
    CHECK(plan.items[6].skipped[0].reason == SkipReason::kNeedsRoot);     // another user's files
    CHECK(plan.items[7].skipped[0].reason == SkipReason::kInUse);         // this very program runs
    for (const ItemPlan& item : plan.items) {
        CHECK(!item.has_work());
    }
    CHECK(!exists(path));

    // Interactive, the system item is planned up to the root check.
    const Plan interactive{rig.plan(std::vector<Item>{system})};
    CHECK(interactive.items[0].skipped[0].reason == SkipReason::kNeedsRoot);
}

TEST_CASE(commands_run_and_only_absolute_programs_are_planned) {
    const Rig rig{};
    Item ok{test_item("t.ok", {})};
    ok.action.parameters.set_list("command", {"/bin/sh", "-c", "exit 0"});
    Item fails{test_item("t.fails", {})};
    fails.action.parameters.set_list("command", {"/bin/sh", "-c", "exit 3"});
    Item relative{test_item("t.relative", {})};
    relative.action.parameters.set_list("command", {"sh", "-c", "exit 0"});
    const std::vector<Item> items{ok, fails, relative};

    const Plan plan{rig.plan(items)};
    CHECK(plan.items[0].commands.size() == 1U);
    CHECK(plan.items[2].commands.empty());
    CHECK(plan.items[2].skipped[0].reason == SkipReason::kUnsafePath);

    const Summary summary{rig.clean(plan, items)};
    // Ordered: failed first, then cleaned, then nothing to do.
    REQUIRE(summary.items.size() == 3U);
    CHECK(summary.items[0].item_id == "t.fails");
    CHECK(summary.items[0].outcome == Outcome::kFailed);
    CHECK(summary.items[1].item_id == "t.ok");
    CHECK(summary.items[1].outcome == Outcome::kCleaned);
    CHECK(summary.items[2].outcome == Outcome::kNothingToDo);
}

TEST_CASE(as_root_another_accounts_files_need_the_worker) {
    Rig rig{};
    REQUIRE(make_file(rig.base + "/theirs.bin", 10U));
    Item item{test_item("t.theirs", {rig.base + "/theirs.bin"})};
    item.has_owner = true;
    item.owner.user = "someone";
    item.owner.uid = 4242U;
    item.owner.home = "/home/someone";
    const std::vector<Item> items{item};
    // The engine believes it is root: the plan is made, but the clean must not delete with root's credentials.
    rig.catalog.identity.effective_uid = 0U;
    rig.catalog.identity.real_uid = 0U;
    const Plan plan{rig.plan(items)};
    REQUIRE(plan.items[0].roots.size() == 1U);
    const Summary summary{rig.clean(plan, items)};
    CHECK(summary.items[0].outcome == Outcome::kSkipped);
    CHECK(exists(rig.base + "/theirs.bin"));

    class FakeWorker final : public house::core::UserRunner {
    public:
        [[nodiscard]] house::core::ItemResult run(const Item& run_item, const ItemPlan& run_plan,
                                                  const EngineContext& run_context) override {
            static_cast<void>(run_plan);
            static_cast<void>(run_context);
            ++calls;
            house::core::ItemResult result{};
            result.item_id = run_item.id;
            result.outcome = Outcome::kCleaned;
            return result;
        }
        int calls{0};
    };
    FakeWorker worker{};
    house::core::CleanOptions options{};
    options.runner = &worker;
    const Summary with_worker{rig.clean(plan, items, options)};
    CHECK(worker.calls == 1);
    CHECK(with_worker.items[0].outcome == Outcome::kCleaned);
    CHECK(exists(rig.base + "/theirs.bin"));  // the fake worker deleted nothing
}

TEST_CASE(summary_order_puts_attention_first_then_space) {
    Summary summary{};
    const std::vector<std::pair<Outcome, std::uint64_t>> results{{Outcome::kNothingToDo, 0U}, {Outcome::kCleaned, 10U},
                                                                 {Outcome::kFailed, 0U},      {Outcome::kCleaned, 99U},
                                                                 {Outcome::kSkipped, 0U},     {Outcome::kPartial, 5U}};
    for (const auto& result : results) {
        house::core::ItemResult item{};
        item.outcome = result.first;
        item.removed_bytes = result.second;
        summary.items.push_back(item);
    }
    house::core::order_summary(summary);
    CHECK(summary.items[0].outcome == Outcome::kFailed);
    CHECK(summary.items[1].outcome == Outcome::kPartial);
    CHECK(summary.items[2].outcome == Outcome::kSkipped);
    CHECK(summary.items[3].removed_bytes == 99U);
    CHECK(summary.items[4].removed_bytes == 10U);
    CHECK(summary.items[5].outcome == Outcome::kNothingToDo);
}
