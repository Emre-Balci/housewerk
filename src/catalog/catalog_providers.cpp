#include "catalog/catalog_providers.hpp"

#include <memory>

#include "catalog/conda.hpp"
#include "catalog/containers.hpp"
#include "catalog/data_providers.hpp"
#include "catalog/editors.hpp"
#include "catalog/hidden.hpp"
#include "catalog/packages.hpp"
#include "catalog/personal.hpp"
#include "catalog/projects.hpp"
#include "catalog/system_packages.hpp"
#include "catalog/tagged_caches.hpp"

namespace house::catalog {

takt::Status register_catalog_providers(core::Registries& registries, std::vector<core::LoadIssue>& issues) {
    takt::Status status{register_catalog_handlers(registries)};
    if (takt::is_ok(status)) {
        status = register_data_providers(registries, issues);
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<TaggedCachesProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<ExtensionVersionsProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<JetBrainsProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<SnapProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<FlatpakProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<SystemPackagesProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<AppImageProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<LostFoundProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<OtherHomesProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<StaleProjectsProvider>());
    }
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<CondaProvider>());
    }
    return status;
}

}  // namespace house::catalog
