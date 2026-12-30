/// @file finder_items.hpp
/// @brief The finder's finds as cleaner items (docs/FEATURES.md, 9, item 6): one per large file, per old file and per
///        set of duplicates, for each target user who turned them on in settings (`finder_items`).
///
/// Every item is in the personal group, never ticked by default, and goes to the trash unless the clean says
/// --no-trash (Item::trash_first). Its id is stable for one path (a hash of it), so a tick survives from one run to
/// the next. The copy of a set that is kept is never an item, and no large or old item names a file of a listed set,
/// so ticking every row cannot remove the last copy. A duplicate set is cleaned by the action "remove-copies", which
/// compares each copy with the one kept again when planning; the walker then refuses a copy changed after that (its
/// ctime is part of the identity the plan records).

#ifndef HOUSE_FEATURES_FINDER_FINDER_ITEMS_HPP
#define HOUSE_FEATURES_FINDER_FINDER_ITEMS_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/item.hpp"
#include "core/registry/handlers.hpp"
#include "core/registry/registry.hpp"
#include "features/finder/finder.hpp"

namespace house::finder {

/// The action of a duplicate set's item.
inline constexpr std::string_view kRemoveCopiesAction{"remove-copies"};

/// @return 16 hexadecimal digits of a 64-bit FNV-1a hash of @p path: the stable part of an item id.
[[nodiscard]] std::string path_key(std::string_view path);

/// @return the items of @p result for @p owner: large files, then old files, then duplicate sets. Files whose path a
///         pattern would read as wildcards or variables are left out (they could not be named safely), and so is a
///         large or old file that belongs to a listed duplicate set, or an old file that is also large.
[[nodiscard]] std::vector<core::Item> make_items(const FindResult& result, const core::ItemOwner& owner);

/// Deletes the paths of the item that still have the contents of the file named by the parameter `keep`, which it
/// never deletes. Each copy is compared with it byte by byte when planning; one that differs, is gone, is not a
/// regular file or is the kept file itself is skipped.
class RemoveCopiesAction final : public core::ActionHandler {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return kRemoveCopiesAction;
    }
    /// `keep`: one absolute, normalized path; at least one path, each absolute and different from `keep`.
    [[nodiscard]] takt::Status validate(const core::Item& item) const override;
    [[nodiscard]] Expected<core::ItemPlan> plan(const core::Item& item,
                                                const core::EngineContext& context) const override;
};

/// For each target user whose settings turn `finder_items` on: searches their user folders and adds make_items().
class FinderProvider final : public core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "finder";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;
};

}  // namespace house::finder

namespace house::core {

/// Adds RemoveCopiesAction and FinderProvider (cmake/Features.cmake, EXTENDS_ENGINE).
[[nodiscard]] takt::Status register_finder_extensions(Registries& registries) noexcept;

}  // namespace house::core

#endif  // HOUSE_FEATURES_FINDER_FINDER_ITEMS_HPP
