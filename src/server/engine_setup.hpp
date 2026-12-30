/// @file engine_setup.hpp
/// @brief Opening the engine with everything this program was built with: the built-in handlers, the features'
///        extensions and the catalog. The command line, the server and the window all open it this way.

#ifndef HOUSE_SERVER_ENGINE_SETUP_HPP
#define HOUSE_SERVER_ENGINE_SETUP_HPP

#include <memory>
#include <string>
#include <vector>

#include "core/catalog/item_json.hpp"
#include "core/engine/session.hpp"
#include "core/registry/registry.hpp"
#include "takt/core/status.hpp"

namespace house::server {

/// Registers the built-in handlers, every feature's extensions (the program's generated
/// register_feature_extensions) and the catalog's handlers and providers. Problems of built-in items go to
/// @p issues. @return kOk or the first registration error (a bug).
[[nodiscard]] takt::Status fill_registries(core::Registries& registries, std::vector<core::LoadIssue>& issues);

/// Opens a session with filled registries. @return the session; null with @p error set (a sentence for the user).
[[nodiscard]] std::unique_ptr<core::Session> open_engine(const core::SessionOptions& options,
                                                         std::vector<core::LoadIssue>& issues, std::string& error);

}  // namespace house::server

#endif  // HOUSE_SERVER_ENGINE_SETUP_HPP
