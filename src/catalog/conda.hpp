/// @file conda.hpp
/// @brief Conda installs: one item for each install found, sized by `conda clean --all --dry-run --json` and cleaned
///        by `conda clean --all --yes`.

#ifndef HOUSE_CATALOG_CONDA_HPP
#define HOUSE_CATALOG_CONDA_HPP

#include <string_view>

#include "core/registry/handlers.hpp"

namespace house::catalog {

/// For each target user, each of ~/miniconda3, ~/anaconda3, ~/miniforge3 and ~/mambaforge that has a bin/conda (a
/// user item), and /opt/conda when it has one (a system item, made once).
class CondaProvider final : public core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "conda";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;
};

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_CONDA_HPP
