/// @file builtin.hpp
/// @brief The handlers every build has (docs/ARCHITECTURE.md, 4.2): actions delete, delete-contents and run; probes size and
///        command-json. Areas add their own (trash, packages, containers...) with their catalog steps.

#ifndef HOUSE_CORE_HANDLERS_BUILTIN_HPP
#define HOUSE_CORE_HANDLERS_BUILTIN_HPP

#include "core/registry/registry.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// Adds the built-in actions and probes to @p registries. @return kOk, or the registry's error (a duplicate id).
[[nodiscard]] takt::Status register_builtin_handlers(Registries& registries);

}  // namespace house::core

#endif  // HOUSE_CORE_HANDLERS_BUILTIN_HPP
