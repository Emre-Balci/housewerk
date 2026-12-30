/// @file catalog.hpp
/// @brief From item JSON to the items of a run: validation through the handlers, the custom-item rules, and one
///        instance of each user-scoped item per target user (docs/ARCHITECTURE.md, 4.4).
///
/// Built-in items (data/catalog/*.json, embedded) and custom items (custom-items.json of the user and of the system)
/// are read by the same parse_items(). Each must pass check_item_shape() and its action's and probe's validate();
/// custom items must also follow the custom-item rules (check_custom_item()), and their paths are checked for each
/// owner when they are made. An invalid built-in item fails a unit test; an invalid custom item is left out and
/// reported.

#ifndef HOUSE_CORE_CATALOG_CATALOG_HPP
#define HOUSE_CORE_CATALOG_CATALOG_HPP

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "core/catalog/item_json.hpp"
#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "core/registry/handlers.hpp"
#include "core/registry/registry.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// The items of one file, as written (before instantiation).
struct ItemTemplates final {
    std::string source;
    std::vector<Item> items;
    bool custom{false};
    /// A user's own custom-items.json: its items are made for that account only, not for every target user.
    bool only_owner{false};
    std::uint32_t owner_uid{0U};
};

/// Custom item ids start with this, so a custom item can never take the place of a built-in one.
inline constexpr std::string_view kCustomIdPrefix{"custom."};

/// @return kOk when @p item passes check_item_shape() and the validate() of its action and probe, which must be
///         registered; kInvalidArgument with @p problem set otherwise.
[[nodiscard]] takt::Status validate_item(const Item& item, const Registries& registries, std::string& problem);

/// The custom-item rules that do not depend on the owner (docs/FEATURES.md): an id starting with "custom.", the
/// groups safe, developer or personal, user scope, the actions delete or delete-contents with the probe size, at
/// least one path, and every path absolute or starting with `~` or a variable.
/// @return kOk, or kInvalidArgument with @p problem set.
[[nodiscard]] takt::Status check_custom_item(const Item& item, std::string& problem);

/// The custom-item rules for one owner: each path, expanded for @p environment, is absolute and normalized; its first
/// wildcard is at least three levels below "/" and not directly in the home; a path without a wildcard passes the
/// guards' lexical check for the item's action (when @p guards is given).
[[nodiscard]] takt::Status check_custom_paths(const Item& item, const platform::UserEnvironment& environment,
                                              const Guards* guards, std::string& problem);

/// Parses @p json and keeps the items that are valid (validate_item, and for custom files check_custom_item); the
/// others, and duplicate ids within the file, are reported in @p issues.
/// @return the status of parse_items().
[[nodiscard]] takt::Status load_templates(std::string_view json, std::string_view source, bool custom,
                                          const Registries& registries, ItemTemplates& templates,
                                          std::vector<LoadIssue>& issues);

/// Makes the items of @p templates for @p context: system-scoped items once; user-scoped items once per target user
/// (only for owner_uid when only_owner is set), owned by that user (id "<id>@<user>"); custom items only for owners
/// whose paths pass check_custom_paths().
[[nodiscard]] std::vector<Item> instantiate_items(const ItemTemplates& templates, const CatalogContext& context,
                                                  std::vector<LoadIssue>& issues);

/// A provider of the items of one file. Its id is the file's area ("user-caches" for data/catalog/user-caches.json,
/// "custom" for custom items).
class TemplateProvider final : public ItemProvider {
public:
    TemplateProvider(std::string id, ItemTemplates templates);

    [[nodiscard]] std::string_view id() const noexcept override {
        return id_;
    }
    void provide(const CatalogContext& context, ItemSink& sink) const override;

private:
    std::string id_;
    ItemTemplates templates_;
};

/// @return the ids that appear more than once in @p items (a provider's bug, or two custom files that agree): the
///         engine keeps the first item of each id.
[[nodiscard]] std::vector<std::string> duplicate_ids(const std::vector<Item>& items);

}  // namespace house::core

#endif  // HOUSE_CORE_CATALOG_CATALOG_HPP
