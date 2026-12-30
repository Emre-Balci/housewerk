#include "core/registry/registry.hpp"
namespace house::core {
takt::Status register_gamma_extensions(Registries& registries) noexcept {
    registries.names.emplace_back("gamma-engine");
    return takt::Status::kOk;
}
}  // namespace house::core
