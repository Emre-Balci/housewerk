#include <string>
#include <string_view>
#include <vector>

#include "core/model/item.hpp"
#include "core/model/item_builder.hpp"
#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

using house::core::check_item_shape;
using house::core::Group;
using house::core::is_valid_handler_id;
using house::core::is_valid_item_id;
using house::core::Item;
using house::core::ItemBuilder;
using house::core::ItemOwner;
using house::core::Scope;

namespace {

[[nodiscard]] Item thumbnails() {
    return ItemBuilder{"user.cache.thumbnails", "Thumbnails", Group::kSafe}
        .description("Small pictures of files, made again when needed.")
        .action("delete-contents")
        .probe("size")
        .path("${XDG_CACHE_HOME}/thumbnails")
        .tag("desktop")
        .checked_by_default(true)
        .take();
}

}  // namespace

TEST_CASE(group_names_round_trip) {
    for (const Group group : house::core::kAllGroups) {
        Group parsed{Group::kSafe};
        CHECK(house::core::parse_group(house::core::group_name(group), parsed) == takt::Status::kOk);
        CHECK(parsed == group);
    }
    Group unchanged{Group::kPersonal};
    CHECK(house::core::parse_group("Safe", unchanged) == takt::Status::kInvalidArgument);
    CHECK(house::core::parse_group("", unchanged) == takt::Status::kInvalidArgument);
    CHECK(unchanged == Group::kPersonal);
}

TEST_CASE(group_traits) {
    CHECK(house::core::group_needs_root(Group::kSystem));
    CHECK(house::core::group_needs_root(Group::kHidden));
    CHECK(!house::core::group_needs_root(Group::kSafe));
    CHECK(!house::core::group_needs_root(Group::kPackages));
    CHECK(!house::core::group_is_cleanable(Group::kReference));
    CHECK(house::core::group_is_cleanable(Group::kPersonal));
}

TEST_CASE(scope_names_round_trip) {
    Scope scope{Scope::kUser};
    CHECK(house::core::parse_scope("system", scope) == takt::Status::kOk);
    CHECK(scope == Scope::kSystem);
    CHECK(house::core::scope_name(scope) == std::string_view{"system"});
    CHECK(house::core::parse_scope("root", scope) == takt::Status::kInvalidArgument);
}

TEST_CASE(item_ids) {
    CHECK(is_valid_item_id("user.cache.thumbnails"));
    CHECK(is_valid_item_id("dev.node_modules"));
    CHECK(is_valid_item_id("system.journal@distro"));
    CHECK(is_valid_item_id("user.cache.thumbnails@ana"));
    CHECK(is_valid_item_id("containers.docker@/var/lib/docker"));
    CHECK(is_valid_item_id("7zip.cache"));
    CHECK(!is_valid_item_id(""));
    CHECK(!is_valid_item_id("User.cache"));
    CHECK(!is_valid_item_id(".cache"));
    CHECK(!is_valid_item_id("cache."));
    CHECK(!is_valid_item_id("user..cache"));
    CHECK(!is_valid_item_id("user cache"));
    CHECK(!is_valid_item_id("user.cache@"));
    CHECK(!is_valid_item_id("user.cache@a@b"));
    CHECK(!is_valid_item_id("user.cache@a b"));
    CHECK(!is_valid_item_id("@ana"));
    CHECK(!is_valid_item_id(std::string(house::core::kMaxItemIdLength + 1U, 'a')));
    CHECK(house::core::item_base_id("user.cache.thumbnails@ana") == std::string_view{"user.cache.thumbnails"});
    CHECK(house::core::item_base_id("user.cache") == std::string_view{"user.cache"});
}

TEST_CASE(handler_ids) {
    CHECK(is_valid_handler_id("delete"));
    CHECK(is_valid_handler_id("delete-contents"));
    CHECK(is_valid_handler_id("docker-df"));
    CHECK(!is_valid_handler_id(""));
    CHECK(!is_valid_handler_id("Delete"));
    CHECK(!is_valid_handler_id("-delete"));
    CHECK(!is_valid_handler_id("9patch"));
    CHECK(!is_valid_handler_id("delete_contents"));
    CHECK(!is_valid_handler_id(std::string(65U, 'a')));
}

TEST_CASE(parameters_text_and_list) {
    house::core::Parameters parameters{};
    parameters.set("unit", "docker.service");
    parameters.set_list("command", {"/usr/bin/journalctl", "--vacuum-time=2weeks"});
    CHECK(parameters.has("unit"));
    CHECK(!parameters.has("missing"));
    const std::string* unit{parameters.text("unit")};
    REQUIRE(unit != nullptr);
    CHECK(*unit == "docker.service");
    CHECK(parameters.text("command") == nullptr);
    const std::vector<std::string>* command{parameters.list("command")};
    REQUIRE(command != nullptr);
    CHECK(command->size() == 2U);
    CHECK(parameters.list("missing") == nullptr);
    parameters.set("unit", "podman.service");
    CHECK(*parameters.text("unit") == "podman.service");
}

TEST_CASE(builder_fills_the_item) {
    const Item item{thumbnails()};
    CHECK(item.id == "user.cache.thumbnails");
    CHECK(item.group == Group::kSafe);
    CHECK(item.scope == Scope::kUser);
    CHECK(item.action.id == "delete-contents");
    CHECK(item.probe.id == "size");
    CHECK(item.paths == (std::vector<std::string>{"${XDG_CACHE_HOME}/thumbnails"}));
    CHECK(item.checked_by_default);
    CHECK(item.count_in_total);
    CHECK(item.has_tag("desktop"));
    CHECK(!item.has_tag("browser"));
    CHECK(check_item_shape(item) == takt::Status::kOk);
}

TEST_CASE(builder_scopes) {
    const Item system{ItemBuilder{"system.journal", "Journal", Group::kSystem}.action("run").probe("size").take()};
    CHECK(system.scope == Scope::kSystem);

    ItemOwner owner{};
    owner.user = "ana";
    owner.uid = 1000U;
    owner.gid = 1000U;
    owner.home = "/home/ana";
    const Item owned{ItemBuilder{"user.cache.pip", "pip", Group::kDeveloper}
                         .action("delete-contents")
                         .probe("size")
                         .owned_by(owner)
                         .take()};
    CHECK(owned.id == "user.cache.pip@ana");
    CHECK(owned.has_owner);
    CHECK(owned.owner.uid == 1000U);
    CHECK(check_item_shape(owned) == takt::Status::kOk);

    const Item reference{ItemBuilder{"reference.home", "Homes", Group::kReference}.probe("size").take()};
    CHECK(reference.action.id == house::core::kNoAction);
    CHECK(reference.scope == Scope::kSystem);
    CHECK(check_item_shape(reference) == takt::Status::kOk);
}

TEST_CASE(item_shape_refusals) {
    Item item{thumbnails()};
    item.id = "Bad id";
    CHECK(check_item_shape(item) == takt::Status::kInvalidArgument);

    item = thumbnails();
    item.name.clear();
    CHECK(check_item_shape(item) == takt::Status::kInvalidArgument);

    item = thumbnails();
    item.probe.id.clear();
    CHECK(check_item_shape(item) == takt::Status::kInvalidArgument);

    item = thumbnails();
    item.tags.emplace_back("Has Space");
    CHECK(check_item_shape(item) == takt::Status::kInvalidArgument);

    // Only reference items have no action, and reference items never have one.
    item = thumbnails();
    item.action.id = house::core::kNoAction;
    CHECK(check_item_shape(item) == takt::Status::kInvalidArgument);
    item = thumbnails();
    item.group = Group::kReference;
    CHECK(check_item_shape(item) == takt::Status::kInvalidArgument);

    item = thumbnails();
    item.has_owner = true;
    item.owner.user = "ana";
    item.owner.home = "home/ana";
    CHECK(check_item_shape(item) == takt::Status::kInvalidArgument);
}

TEST_CASE(model_names) {
    CHECK(house::core::measure_state_name(house::core::MeasureState::kPartial) == std::string_view{"partial"});
    CHECK(house::core::root_action_name(house::core::RootAction::kDeleteContents) ==
          std::string_view{"delete-contents"});
    CHECK(house::core::skip_reason_name(house::core::SkipReason::kTooBroad) == std::string_view{"too-broad"});
    CHECK(house::core::outcome_name(house::core::Outcome::kNothingToDo) == std::string_view{"nothing-to-do"});
    CHECK(house::core::outcome_needs_attention(house::core::Outcome::kFailed));
    CHECK(!house::core::outcome_needs_attention(house::core::Outcome::kCleaned));
}

TEST_CASE(measurement_content_and_plan_totals) {
    house::core::Measurement measurement{};
    CHECK(!measurement.has_content());
    measurement.state = house::core::MeasureState::kPartial;
    measurement.bytes = 4096U;
    CHECK(measurement.has_content());
    measurement.state = house::core::MeasureState::kFailed;
    CHECK(!measurement.has_content());

    house::core::Plan plan{};
    house::core::ItemPlan first{};
    first.estimated_bytes = 100U;
    CHECK(!first.has_work());
    first.roots.emplace_back();
    CHECK(first.has_work());
    house::core::ItemPlan second{};
    second.estimated_bytes = 23U;
    plan.items.push_back(first);
    plan.items.push_back(second);
    CHECK(plan.estimated_bytes() == 123U);
}
