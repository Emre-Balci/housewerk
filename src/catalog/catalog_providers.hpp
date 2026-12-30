/// @file catalog_providers.hpp
/// @brief Registration of every provider of the catalog: the data files first, then the providers written in code,
///        which is also the display order within a group.

#ifndef HOUSE_CATALOG_CATALOG_PROVIDERS_HPP
#define HOUSE_CATALOG_CATALOG_PROVIDERS_HPP

#include <vector>

#include "core/catalog/item_json.hpp"
#include "core/registry/registry.hpp"
#include "takt/core/status.hpp"

namespace house::catalog {

/// Adds the catalog's own handlers (container-df) and every catalog provider to @p registries, whose built-in
/// handlers must be registered already. Problems of built-in
/// items go to @p issues. @return kOk or the first error.
[[nodiscard]] takt::Status register_catalog_providers(core::Registries& registries,
                                                      std::vector<core::LoadIssue>& issues);

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_CATALOG_PROVIDERS_HPP
