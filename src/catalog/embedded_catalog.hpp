/// @file embedded_catalog.hpp
/// @brief The built-in catalog files (data/catalog/*.json), embedded at build time (cmake/EmbedCatalog.cmake).

#ifndef HOUSE_CATALOG_EMBEDDED_CATALOG_HPP
#define HOUSE_CATALOG_EMBEDDED_CATALOG_HPP

#include <string_view>
#include <vector>

namespace house::catalog {

struct EmbeddedFile final {
    std::string_view area;  ///< the file's name without ".json": "user-caches"
    std::string_view text;  ///< the file's bytes, which live as long as the program
};

/// @return every built-in catalog file, in name order.
[[nodiscard]] std::vector<EmbeddedFile> embedded_catalog();

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_EMBEDDED_CATALOG_HPP
