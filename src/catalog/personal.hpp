/// @file personal.hpp
/// @brief Personal items that need code: the `lost+found` folders of the local file systems.

#ifndef HOUSE_CATALOG_PERSONAL_HPP
#define HOUSE_CATALOG_PERSONAL_HPP

#include <string_view>

#include "core/registry/handlers.hpp"

namespace house::catalog {

/// One system item with the contents of `<mount point>/lost+found` of every local disk file system (each once) that
/// has such a folder: what fsck recovered from damaged file systems. Cleaned by root only.
class LostFoundProvider final : public core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "lost-found";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;
};

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_PERSONAL_HPP
