#include "server/engine_setup.hpp"

#include <utility>

#include "catalog/catalog_providers.hpp"
#include "core/handlers/builtin.hpp"

namespace house::server {

takt::Status fill_registries(core::Registries& registries, std::vector<core::LoadIssue>& issues) {
    takt::Status status{core::register_builtin_handlers(registries)};
    if (takt::is_ok(status)) {
        status = core::register_feature_extensions(registries);
    }
    if (takt::is_ok(status)) {
        status = catalog::register_catalog_providers(registries, issues);
    }
    return status;
}

std::unique_ptr<core::Session> open_engine(const core::SessionOptions& options, std::vector<core::LoadIssue>& issues,
                                           std::string& error) {
    core::Registries registries{};
    if (!takt::is_ok(fill_registries(registries, issues))) {
        error = "the built-in handlers could not be registered";
        return nullptr;
    }
    core::SessionError session_error{};
    std::unique_ptr<core::Session> session{core::Session::open(std::move(registries), options, session_error)};
    if (session == nullptr) {
        error = session_error.message;
    }
    return session;
}

}  // namespace house::server
