#include "catalog/data_providers.hpp"

#include <memory>
#include <string>
#include <utility>

#include "catalog/embedded_catalog.hpp"
#include "core/catalog/catalog.hpp"

namespace house::catalog {

takt::Status register_data_providers(core::Registries& registries, std::vector<core::LoadIssue>& issues) {
    takt::Status status{takt::Status::kOk};
    for (const EmbeddedFile& file : embedded_catalog()) {
        const std::string source{"data/catalog/" + std::string{file.area} + ".json"};
        core::ItemTemplates templates{};
        takt::Status loaded{core::load_templates(file.text, source, false, registries, templates, issues)};
        if (takt::is_ok(loaded)) {
            loaded = registries.providers.add(
                std::make_unique<core::TemplateProvider>(std::string{file.area}, std::move(templates)));
        }
        if (takt::is_ok(status)) {
            status = loaded;
        }
    }
    return status;
}

}  // namespace house::catalog
