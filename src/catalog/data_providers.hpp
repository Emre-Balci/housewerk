/// @file data_providers.hpp
/// @brief The providers of the built-in items that are data (data/catalog/*.json): one per file.

#ifndef HOUSE_CATALOG_DATA_PROVIDERS_HPP
#define HOUSE_CATALOG_DATA_PROVIDERS_HPP

#include <vector>

#include "core/catalog/item_json.hpp"
#include "core/registry/registry.hpp"
#include "takt/core/status.hpp"

namespace house::catalog {

/// Loads every embedded catalog file through the handlers already in @p registries (register them first) and adds
/// one provider per file, named after its area. Items that do not load are left out and reported in @p issues: for
/// built-in items that is a bug, which the unit tests catch.
/// @return kOk, or the first error of a file that is not a catalog or of adding a provider.
[[nodiscard]] takt::Status register_data_providers(core::Registries& registries, std::vector<core::LoadIssue>& issues);

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_DATA_PROVIDERS_HPP
