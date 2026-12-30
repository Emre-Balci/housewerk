#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/model/item_builder.hpp"
#include "core/registry/handlers.hpp"
#include "core/registry/registry.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

using house::core::CatalogContext;
using house::core::EngineContext;
using house::core::Group;
using house::core::Item;
using house::core::ItemBuilder;
using house::core::ItemSink;

namespace {

class FakeAction final : public house::core::ActionHandler {
public:
    explicit FakeAction(std::string id) : id_{std::move(id)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return id_;
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override {
        return item.paths.empty() ? takt::Status::kInvalidArgument : takt::Status::kOk;
    }
    [[nodiscard]] house::Expected<house::core::ItemPlan> plan(const Item& item,
                                                              const EngineContext& context) const override {
        static_cast<void>(context);
        house::core::ItemPlan plan{};
        plan.item_id = item.id;
        return house::Expected<house::core::ItemPlan>::success(std::move(plan));
    }

private:
    std::string id_;
};

class FakeProvider final : public house::core::ItemProvider {
public:
    FakeProvider(std::string id, std::vector<std::string> items) : id_{std::move(id)}, items_{std::move(items)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return id_;
    }
    void provide(const CatalogContext& context, ItemSink& sink) const override {
        for (const std::string& item : items_) {
            // A provider for the light build adds what it can; here: everything but "full.*" items.
            if (!context.light || (item.rfind("full.", 0U) != 0U)) {
                sink.add(ItemBuilder{item, item, Group::kSafe}.action("fake").probe("size").take());
            }
        }
    }

private:
    std::string id_;
    std::vector<std::string> items_;
};

}  // namespace

TEST_CASE(registry_adds_and_finds) {
    house::core::ActionRegistry actions{};
    CHECK(actions.add(std::make_unique<FakeAction>("delete")) == takt::Status::kOk);
    CHECK(actions.add(std::make_unique<FakeAction>("run")) == takt::Status::kOk);
    CHECK(actions.size() == 2U);
    const house::core::ActionHandler* found{actions.find("run")};
    REQUIRE(found != nullptr);
    CHECK(found->id() == std::string_view{"run"});
    CHECK(actions.find("missing") == nullptr);
    CHECK(actions.get(0U).id() == std::string_view{"delete"});
}

TEST_CASE(registry_refuses_duplicates_and_bad_ids) {
    house::core::ActionRegistry actions{};
    CHECK(actions.add(std::make_unique<FakeAction>("delete")) == takt::Status::kOk);
    CHECK(actions.add(std::make_unique<FakeAction>("delete")) == takt::Status::kAlreadyExists);
    CHECK(actions.add(std::make_unique<FakeAction>("Bad Id")) == takt::Status::kInvalidArgument);
    CHECK(actions.add(nullptr) == takt::Status::kInvalidArgument);
    CHECK(actions.size() == 1U);
}

TEST_CASE(default_execute_has_nothing_to_do) {
    const FakeAction action{"fake"};
    const Item item{ItemBuilder{"a.b", "A", Group::kSafe}.action("fake").probe("size").path("/tmp/x").take()};
    CHECK(action.validate(item) == takt::Status::kOk);
    const EngineContext context{};
    const house::Expected<house::core::ItemPlan> plan{action.plan(item, context)};
    REQUIRE(plan.has_value());
    const house::core::ItemResult result{action.execute(item, plan.value(), context)};
    CHECK(result.item_id == "a.b");
    CHECK(result.outcome == house::core::Outcome::kNothingToDo);
}

TEST_CASE(providers_run_in_order_and_stamp_their_items) {
    house::core::ProviderRegistry providers{};
    CHECK(providers.add(std::make_unique<FakeProvider>("browsers", std::vector<std::string>{"b.one", "b.two"})) ==
          takt::Status::kOk);
    CHECK(providers.add(std::make_unique<FakeProvider>(
              "dev-tools", std::vector<std::string>{"d.one", "full.only", "d.two"})) == takt::Status::kOk);

    CatalogContext context{};
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<Item> items{house::core::provide_items(providers, context, issues)};
    CHECK(issues.empty());
    REQUIRE(items.size() == 5U);
    CHECK(items[0].id == "b.one");
    CHECK(items[0].provider == "browsers");
    CHECK(items[0].order == 0U);
    CHECK(items[1].order == 1U);
    CHECK(items[2].id == "d.one");
    CHECK(items[2].provider == "dev-tools");
    CHECK(items[2].order == 0U);
    CHECK(items[4].order == 2U);

    context.light = true;
    const std::vector<Item> light{house::core::provide_items(providers, context, issues)};
    CHECK(light.size() == 4U);
}
