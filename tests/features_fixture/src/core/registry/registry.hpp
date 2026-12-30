// The fixture's stand-in for Housewerk's Registries.
#ifndef FIXTURE_REGISTRY_HPP
#define FIXTURE_REGISTRY_HPP

#include <string>
#include <vector>

#include "cli/cli_context.hpp"

namespace house::core {
struct Registries {
    std::vector<std::string> names;
};
takt::Status register_feature_extensions(Registries& context) noexcept;
}  // namespace house::core

#endif
