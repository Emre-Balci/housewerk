#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/catalog/catalog.hpp"
#include "core/catalog/item_json.hpp"
#include "core/guards/guards.hpp"
#include "core/registry/registry.hpp"
#include "platform/environment.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

using house::core::Item;
using house::core::ItemTemplates;
using house::core::LoadIssue;
using house::core::Registries;
using house::core::Scope;

namespace {

/// Accepts items with at least one path, like the real deleting actions.
class PathAction final : public house::core::ActionHandler {
public:
    explicit PathAction(std::string id) : id_{std::move(id)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return id_;
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override {
        return item.paths.empty() ? takt::Status::kInvalidArgument : takt::Status::kOk;
    }
    [[nodiscard]] house::Expected<house::core::ItemPlan> plan(
        const Item& item, const house::core::EngineContext& context) const override {
        static_cast<void>(item);
        static_cast<void>(context);
        return house::Expected<house::core::ItemPlan>::success(house::core::ItemPlan{});
    }

private:
    std::string id_;
};

class AnyProbe final : public house::core::ProbeHandler {
public:
    explicit AnyProbe(std::string id) : id_{std::move(id)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return id_;
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override {
        static_cast<void>(item);
        return takt::Status::kOk;
    }
    [[nodiscard]] house::core::Measurement measure(const Item& item,
                                                   const house::core::EngineContext& context) const override {
        static_cast<void>(item);
        static_cast<void>(context);
        return house::core::Measurement{};
    }

private:
    std::string id_;
};

[[nodiscard]] Registries registries() {
    Registries result{};
    CHECK(result.actions.add(std::make_unique<PathAction>("delete")) == takt::Status::kOk);
    CHECK(result.actions.add(std::make_unique<PathAction>("delete-contents")) == takt::Status::kOk);
    CHECK(result.actions.add(std::make_unique<PathAction>("run")) == takt::Status::kOk);
    CHECK(result.probes.add(std::make_unique<AnyProbe>("size")) == takt::Status::kOk);
    CHECK(result.probes.add(std::make_unique<AnyProbe>("docker-df")) == takt::Status::kOk);
    return result;
}

[[nodiscard]] house::core::TargetUser user(const std::string& name, const std::uint32_t uid) {
    house::core::TargetUser target{};
    target.account.name = name;
    target.account.uid = uid;
    target.account.gid = uid;
    target.account.home = "/home/" + name;
    house::Expected<house::platform::UserEnvironment> environment{
        house::platform::make_user_environment(name, "/home/" + name, house::platform::Variables{}, "")};
    CHECK(environment.has_value());
    target.environment = environment.take();
    return target;
}

constexpr std::string_view kFile{R"({
  "schema": 1,
  "items": [
    {
      "id": "user.cache.thumbnails",
      "name": "Thumbnails",
      "description": "Small pictures.",
      "group": "safe",
      "tags": ["desktop"],
      "action": "delete-contents",
      "paths": ["${XDG_CACHE_HOME}/thumbnails"],
      "checked_by_default": true,
      "a_future_member": {"ignored": true}
    },
    {
      "id": "system.journal",
      "name": "Journal",
      "group": "system",
      "action": {"id": "run", "command": ["/usr/bin/journalctl", "--vacuum-time=2weeks"], "unit": "journal"},
      "probe": {"id": "docker-df", "engine": "docker"},
      "paths": ["/var/log/journal"],
      "min_age_days": 14,
      "keep_newest": 2,
      "guard_process": ["journalctl"],
      "recyclable": false,
      "count_in_total": false,
      "needs_restart_check": true
    },
    {"id": "bad.group", "name": "Bad", "group": "everything", "action": "delete", "paths": ["/x"]},
    {"id": "no.name", "group": "safe", "action": "delete", "paths": ["/x"]},
    {"id": "reference.homes", "name": "Homes", "group": "reference", "paths": ["/home"]}
  ]
})"};

}  // namespace

TEST_CASE(item_json_reads_every_member_and_defaults) {
    std::vector<Item> items{};
    std::vector<LoadIssue> issues{};
    REQUIRE(house::core::parse_items(kFile, "test.json", items, issues) == takt::Status::kOk);
    REQUIRE(items.size() == 3U);
    REQUIRE(issues.size() == 2U);
    CHECK(issues[0].item_id == "bad.group");
    CHECK(issues[0].message.find("unknown group") != std::string::npos);
    CHECK(issues[1].item_id == "no.name");
    CHECK(issues[1].source == "test.json");

    const Item& thumbnails{items[0]};
    CHECK(thumbnails.scope == Scope::kUser);
    CHECK(thumbnails.probe.id == "size");
    CHECK(thumbnails.action.id == "delete-contents");
    CHECK(thumbnails.checked_by_default);
    CHECK(thumbnails.count_in_total);
    CHECK(thumbnails.tags == (std::vector<std::string>{"desktop"}));

    const Item& journal{items[1]};
    CHECK(journal.scope == Scope::kSystem);
    CHECK(journal.action.id == "run");
    REQUIRE(journal.action.parameters.list("command") != nullptr);
    CHECK(journal.action.parameters.list("command")->size() == 2U);
    CHECK(*journal.action.parameters.text("unit") == "journal");
    CHECK(journal.probe.id == "docker-df");
    CHECK(*journal.probe.parameters.text("engine") == "docker");
    CHECK(journal.min_age_days == 14U);
    CHECK(journal.keep_newest == 2U);
    CHECK(journal.guard_process == (std::vector<std::string>{"journalctl"}));
    CHECK(!journal.count_in_total);
    CHECK(journal.needs_restart_check);

    CHECK(items[2].action.id == house::core::kNoAction);
}

TEST_CASE(item_json_refuses_files_that_are_not_catalogs) {
    std::vector<Item> items{};
    std::vector<LoadIssue> issues{};
    CHECK(house::core::parse_items("{}", "a", items, issues) == takt::Status::kInvalidArgument);
    CHECK(house::core::parse_items("[]", "a", items, issues) == takt::Status::kInvalidArgument);
    CHECK(house::core::parse_items(R"({"items": [{"id": 1}]})", "a", items, issues) == takt::Status::kInvalidArgument);
    CHECK(house::core::parse_items(R"({"schema": 2, "items": []})", "a", items, issues) == takt::Status::kNotSupported);
    CHECK(house::core::parse_items(R"({"items": [)", "a", items, issues) == takt::Status::kInvalidArgument);
    CHECK(items.empty());
    CHECK(issues.size() == 5U);
    CHECK(house::core::parse_items(R"({"items": []})", "a", items, issues) == takt::Status::kOk);
}

TEST_CASE(templates_are_validated_by_their_handlers) {
    const Registries handlers{registries()};
    ItemTemplates templates{};
    std::vector<LoadIssue> issues{};
    REQUIRE(house::core::load_templates(R"({"items": [
        {"id": "a.ok", "name": "A", "group": "safe", "action": "delete", "paths": ["/tmp/a"]},
        {"id": "a.ok", "name": "A again", "group": "safe", "action": "delete", "paths": ["/tmp/a"]},
        {"id": "b.unknown", "name": "B", "group": "safe", "action": "shred", "paths": ["/tmp/b"]},
        {"id": "c.refused", "name": "C", "group": "safe", "action": "delete"},
        {"id": "d.probe", "name": "D", "group": "safe", "action": "delete", "probe": "nope", "paths": ["/x"]}
    ]})",
                                        "built-in.json", false, handlers, templates, issues) == takt::Status::kOk);
    REQUIRE(templates.items.size() == 1U);
    CHECK(templates.items[0].id == "a.ok");
    REQUIRE(issues.size() == 4U);
    CHECK(issues[0].message.find("twice") != std::string::npos);
    CHECK(issues[1].message.find("unknown action") != std::string::npos);
    CHECK(issues[2].message.find("refuses") != std::string::npos);
    CHECK(issues[3].message.find("unknown probe") != std::string::npos);
}

TEST_CASE(custom_items_follow_the_custom_rules) {
    const Registries handlers{registries()};
    ItemTemplates templates{};
    std::vector<LoadIssue> issues{};
    REQUIRE(house::core::load_templates(R"({"items": [
        {"id": "custom.build", "name": "Build", "group": "developer", "action": "delete", "paths": ["~/src/x/build"]},
        {"id": "my.build", "name": "No prefix", "group": "safe", "action": "delete", "paths": ["~/a/b"]},
        {"id": "custom.sys", "name": "System", "group": "system", "action": "delete", "paths": ["/var/x/y"]},
        {"id": "custom.run", "name": "Run", "group": "safe", "action": "run", "paths": ["/tmp/x/y"]},
        {"id": "custom.rel", "name": "Relative", "group": "safe", "action": "delete", "paths": ["src/build"]},
        {"id": "custom.probe", "name": "Probe", "group": "safe", "action": "delete", "probe": "docker-df",
         "paths": ["/tmp/a/b"]}
    ]})",
                                        "custom-items.json", true, handlers, templates, issues) == takt::Status::kOk);
    REQUIRE(templates.items.size() == 1U);
    CHECK(templates.items[0].id == "custom.build");
    CHECK(issues.size() == 5U);
}

TEST_CASE(custom_paths_are_checked_for_each_owner) {
    const house::core::TargetUser ana{user("ana", 1000U)};
    Item item{};
    item.id = "custom.x";
    item.action.id = "delete";

    const auto check{[&](const std::string& path) {
        item.paths = {path};
        std::string problem{};
        return house::core::check_custom_paths(item, ana.environment, nullptr, problem);
    }};
    CHECK(check("~/src/project/build") == takt::Status::kOk);
    CHECK(check("~/src/*/build") == takt::Status::kOk);
    CHECK(check("/data/projects/*") == takt::Status::kOk);
    // A wildcard directly in the home, or less than three levels below "/".
    CHECK(check("~/*") == takt::Status::kInvalidArgument);
    CHECK(check("~/*.log") == takt::Status::kInvalidArgument);
    CHECK(check("/data/*") == takt::Status::kInvalidArgument);
    CHECK(check("/*/cache") == takt::Status::kInvalidArgument);
    CHECK(check("/data/**/x") == takt::Status::kInvalidArgument);
    CHECK(check("~/../bob/x") == takt::Status::kInvalidArgument);
    CHECK(check("$UNSET/x") == takt::Status::kInvalidArgument);

    // With the guards: a literal path must pass their lexical check.
    house::core::GuardInputs inputs{};
    house::platform::Mount root{};
    root.mount_point = "/";
    root.root = "/";
    root.type = "ext4";
    root.kind = house::platform::FsKind::kLocal;
    inputs.mounts.push_back(root);
    inputs.users.push_back(ana);
    const house::core::Guards guards{std::move(inputs)};
    item.paths = {"~/.cache"};
    std::string problem{};
    CHECK(house::core::check_custom_paths(item, ana.environment, &guards, problem) == takt::Status::kInvalidArgument);
    CHECK(problem.find("refused") != std::string::npos);
    item.paths = {"~/.cache/my-tool"};
    CHECK(house::core::check_custom_paths(item, ana.environment, &guards, problem) == takt::Status::kOk);
}

TEST_CASE(templates_are_made_once_per_target_user) {
    const Registries handlers{registries()};
    ItemTemplates templates{};
    std::vector<LoadIssue> issues{};
    REQUIRE(house::core::load_templates(kFile, "test.json", false, handlers, templates, issues) == takt::Status::kOk);
    REQUIRE(templates.items.size() == 3U);

    house::core::CatalogContext context{};
    context.users = {user("ana", 1000U), user("bob", 1001U)};
    std::vector<LoadIssue> made_issues{};
    const std::vector<Item> items{house::core::instantiate_items(templates, context, made_issues)};
    // Thumbnails for each user, the journal and the reference item once.
    REQUIRE(items.size() == 4U);
    CHECK(items[0].id == "user.cache.thumbnails@ana");
    CHECK(items[0].has_owner);
    CHECK(items[0].owner.uid == 1000U);
    CHECK(items[0].owner.home == "/home/ana");
    CHECK(items[1].id == "user.cache.thumbnails@bob");
    CHECK(items[2].id == "system.journal");
    CHECK(!items[2].has_owner);
    CHECK(made_issues.empty());

    // Root logged in directly: no target user, so only the system and reference items.
    context.users.clear();
    CHECK(house::core::instantiate_items(templates, context, made_issues).size() == 2U);
}

TEST_CASE(custom_instances_are_named_and_checked_per_owner) {
    const Registries handlers{registries()};
    ItemTemplates templates{};
    std::vector<LoadIssue> issues{};
    REQUIRE(house::core::load_templates(R"({"items": [
        {"id": "custom.build", "name": "Build", "group": "developer", "action": "delete",
         "paths": ["${PROJECT}/build"]}
    ]})",
                                        "custom-items.json", true, handlers, templates, issues) == takt::Status::kOk);
    house::core::CatalogContext context{};
    house::core::TargetUser ana{user("ana", 1000U)};
    ana.environment.variables["PROJECT"] = "/home/ana/src/app";
    context.users = {ana, user("bob", 1001U)};
    std::vector<LoadIssue> made_issues{};
    const std::vector<Item> items{house::core::instantiate_items(templates, context, made_issues)};
    REQUIRE(items.size() == 1U);
    CHECK(items[0].id == "custom.build@ana");
    CHECK(items[0].name == "Build (custom)");
    REQUIRE(made_issues.size() == 1U);
    CHECK(made_issues[0].item_id == "custom.build@bob");

    // A user's own file: made for that user only.
    templates.only_owner = true;
    templates.owner_uid = 1001U;
    made_issues.clear();
    CHECK(house::core::instantiate_items(templates, context, made_issues).empty());
    CHECK(made_issues.size() == 1U);
    templates.owner_uid = 1000U;
    made_issues.clear();
    CHECK(house::core::instantiate_items(templates, context, made_issues).size() == 1U);
    CHECK(made_issues.empty());
}

TEST_CASE(duplicate_ids_are_found) {
    std::vector<Item> items(4U);
    items[0].id = "a";
    items[1].id = "b";
    items[2].id = "a";
    items[3].id = "c";
    CHECK(house::core::duplicate_ids(items) == (std::vector<std::string>{"a"}));
}
