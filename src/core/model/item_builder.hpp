/// @file item_builder.hpp
/// @brief ItemBuilder: builds an Item in code, for providers (C++17 has no designated initialisers).
///
/// @code
///   Item item{ItemBuilder{"user.cache.thumbnails", "Thumbnails", Group::kSafe}
///                 .description("Small pictures of files, made again when needed.")
///                 .action("delete-contents").probe("size")
///                 .path("${XDG_CACHE_HOME}/thumbnails")
///                 .checked_by_default(true)
///                 .take()};
/// @endcode
///
/// The builder does not validate: the catalog checks every item (check_item_shape and the handlers' validate()).

#ifndef HOUSE_CORE_MODEL_ITEM_BUILDER_HPP
#define HOUSE_CORE_MODEL_ITEM_BUILDER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "core/model/item.hpp"

namespace house::core {

class ItemBuilder final {
public:
    ItemBuilder(std::string id, std::string name, Group group);

    ItemBuilder& description(std::string text);
    ItemBuilder& tag(std::string tag);
    /// Makes the item system-scoped.
    ItemBuilder& system_scope() noexcept;
    /// Makes the item user-scoped for @p owner, and appends "@<user>" to its id.
    ItemBuilder& owned_by(ItemOwner owner);
    ItemBuilder& action(std::string id);
    ItemBuilder& action_parameter(std::string key, std::string value);
    ItemBuilder& action_list(std::string key, std::vector<std::string> values);
    ItemBuilder& probe(std::string id);
    ItemBuilder& probe_parameter(std::string key, std::string value);
    ItemBuilder& probe_list(std::string key, std::vector<std::string> values);
    ItemBuilder& path(std::string path);
    ItemBuilder& min_age_days(std::uint32_t days) noexcept;
    ItemBuilder& keep_newest(std::uint32_t count) noexcept;
    ItemBuilder& guard_process(std::string program);
    ItemBuilder& checked_by_default(bool checked) noexcept;
    ItemBuilder& recyclable(bool recyclable) noexcept;
    /// Recyclable, and to the trash unless the clean says delete for good.
    ItemBuilder& trash_first() noexcept;
    ItemBuilder& count_in_total(bool count) noexcept;
    ItemBuilder& needs_restart_check(bool check) noexcept;

    /// @return the item; the builder is left empty.
    [[nodiscard]] Item take() noexcept;

private:
    Item item_;
};

}  // namespace house::core

#endif  // HOUSE_CORE_MODEL_ITEM_BUILDER_HPP
