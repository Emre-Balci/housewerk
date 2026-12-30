#include "core/registry/registry.hpp"
int alpha_value() noexcept;
int alpha_value() noexcept {
    return 1;
}
namespace house::core {
takt::Status register_alpha_extensions(Registries& registries) noexcept {
    registries.names.emplace_back("alpha-engine");
    return takt::Status::kOk;
}
}  // namespace house::core
