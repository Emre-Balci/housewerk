#include "core/handlers/builtin.hpp"

#include <memory>

#include "core/handlers/command_json_probe.hpp"
#include "core/handlers/config_edit_action.hpp"
#include "core/handlers/delete_action.hpp"
#include "core/handlers/run_action.hpp"
#include "core/handlers/size_probe.hpp"
#include "core/handlers/trash_handlers.hpp"

namespace house::core {

takt::Status register_builtin_handlers(Registries& registries) {
    takt::Status status{registries.actions.add(std::make_unique<DeleteAction>(false))};
    if (takt::is_ok(status)) {
        status = registries.actions.add(std::make_unique<DeleteAction>(true));
    }
    if (takt::is_ok(status)) {
        status = registries.actions.add(std::make_unique<RunAction>());
    }
    if (takt::is_ok(status)) {
        status = registries.actions.add(std::make_unique<ConfigEditAction>());
    }
    if (takt::is_ok(status)) {
        status = registries.actions.add(std::make_unique<TrashEmptyAction>());
    }
    if (takt::is_ok(status)) {
        status = registries.probes.add(std::make_unique<TrashProbe>());
    }
    if (takt::is_ok(status)) {
        status = registries.probes.add(std::make_unique<SizeProbe>());
    }
    if (takt::is_ok(status)) {
        status = registries.probes.add(std::make_unique<CommandJsonProbe>());
    }
    return status;
}

}  // namespace house::core
