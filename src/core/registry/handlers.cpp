#include "core/registry/handlers.hpp"

#include <utility>

#include "core/registry/registry.hpp"

namespace house::core {

ItemResult ActionHandler::execute(const Item& item, const ItemPlan& plan, const EngineContext& context) const {
    static_cast<void>(plan);     // unused here
    static_cast<void>(context);  // unused here
    ItemResult result{};
    result.item_id = item.id;
    result.outcome = Outcome::kNothingToDo;
    return result;
}

std::string ProbeHandler::lane(const Item& item, const EngineContext& context) const {
    static_cast<void>(item);     // unused here
    static_cast<void>(context);  // unused here
    return std::string{id()};
}

void ItemSink::begin(const std::string_view provider) {
    provider_ = provider;
    next_order_ = 0U;
}

void ItemSink::add(Item item) {
    item.provider = provider_;
    item.order = next_order_;
    ++next_order_;
    items_->push_back(std::move(item));
}

void ItemSink::report(std::string item_id, std::string message) {
    issues_->push_back(LoadIssue{provider_, std::move(item_id), std::move(message)});
}

std::vector<Item> provide_items(const ProviderRegistry& providers, const CatalogContext& context,
                                std::vector<LoadIssue>& issues) {
    std::vector<Item> items{};
    ItemSink sink{items, issues};
    for (std::size_t index{0U}; index < providers.size(); ++index) {
        const ItemProvider& provider{providers.get(index)};
        sink.begin(provider.id());
        provider.provide(context, sink);
    }
    return items;
}

}  // namespace house::core
