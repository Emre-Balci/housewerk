/// @file containers.hpp
/// @brief Container engines (Docker, Podman): the probe "container-df", which asks the engine how much space it
///        could reclaim, and the registration of the catalog's own handlers.
///
/// Cleaning goes through the engine's own commands (`docker builder prune`, `podman image prune`...), written in
/// data/catalog/containers.json as `run` actions: the engine's storage (/var/lib/docker, ~/.local/share/containers)
/// is never deleted as files, and the guards refuse it anyway.

#ifndef HOUSE_CATALOG_CONTAINERS_HPP
#define HOUSE_CATALOG_CONTAINERS_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/registry/handlers.hpp"
#include "core/registry/registry.hpp"
#include "takt/core/status.hpp"

namespace house::catalog {

/// Parameters: `engine` (the program: "docker", "podman", or an absolute path) and `kinds` (the types of
/// `system df` to add up: "Images", "Containers", "Local Volumes", "Build Cache"). Measures the reclaimable space the
/// engine reports. Absent when the engine is not installed; unavailable when its service is not reachable, or for
/// another account's item (an engine run as root would report root's storage, not that account's).
class ContainerDfProbe final : public core::ProbeHandler {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "container-df";
    }
    [[nodiscard]] takt::Status validate(const core::Item& item) const override;
    [[nodiscard]] core::Measurement measure(const core::Item& item, const core::EngineContext& context) const override;
};

/// @return the bytes of a size as Docker and Podman print it ("1.234GB", "16.38kB", "0B", "512 B"; decimal units),
///         ignoring what follows (" (45%)"). kInvalidArgument when it is not one.
[[nodiscard]] takt::Status parse_engine_size(std::string_view text, std::uint64_t& bytes);

/// @return the sum of the Reclaimable sizes of the lines of `system df --format {{json .}}` whose Type is one of
///         @p kinds. kInvalidArgument when no line parses.
[[nodiscard]] takt::Status reclaimable_bytes(std::string_view output, const std::vector<std::string>& kinds,
                                             std::uint64_t& bytes);

/// Registers the handlers of the catalog's areas (container-df). Call before the catalog's providers, whose items
/// are validated with them.
[[nodiscard]] takt::Status register_catalog_handlers(core::Registries& registries);

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_CONTAINERS_HPP
