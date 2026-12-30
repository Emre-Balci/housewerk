/// @file engine_setup.hpp
/// @brief Opening the engine for a command: the registries filled from every part this program was built with.

#ifndef HOUSE_CLI_ENGINE_SETUP_HPP
#define HOUSE_CLI_ENGINE_SETUP_HPP

#include <memory>

#include "cli/cli_context.hpp"
#include "core/engine/session.hpp"
#include "core/registry/registry.hpp"

namespace house::cli {

/// Opens a session with @p options (its `light` is set from the context). On failure writes "error: ..." to the
/// context's error output and returns null.
[[nodiscard]] std::unique_ptr<core::Session> open_session(core::SessionOptions options, const CliContext& context);

}  // namespace house::cli

#endif  // HOUSE_CLI_ENGINE_SETUP_HPP
