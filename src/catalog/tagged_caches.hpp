/// @file tagged_caches.hpp
/// @brief Caches that say so themselves: folders directly in a user's ~/.cache holding a CACHEDIR.TAG (the Cache
///        Directory Tagging specification), which their program promises to make again.

#ifndef HOUSE_CATALOG_TAGGED_CACHES_HPP
#define HOUSE_CATALOG_TAGGED_CACHES_HPP

#include <string>
#include <string_view>

#include "core/registry/handlers.hpp"

namespace house::catalog {

/// The first line of a valid CACHEDIR.TAG.
inline constexpr std::string_view kCacheDirSignature{"Signature: 8a477f597d28d172789f06886806bc55"};

class TaggedCachesProvider final : public core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "tagged-caches";
    }
    /// One item per tagged folder of each target user's cache folder, except the folders the built-in catalog
    /// already names (they would be counted twice).
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;
};

/// @return the item id part made of the folder name @p name: lower case letters, digits, '.', '-' and '_', others
///         as '-'; empty when nothing usable is left.
[[nodiscard]] std::string id_part_of(std::string_view name);

/// @return true when @p text starts with the CACHEDIR.TAG signature.
[[nodiscard]] bool is_cache_tag(std::string_view text) noexcept;

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_TAGGED_CACHES_HPP
