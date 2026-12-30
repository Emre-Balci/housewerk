#include "cli/store_commands.hpp"

namespace house::cli {

takt::Status add_store_commands(CliContext& context) noexcept {
    takt::Status status{add_exclusions_command(context)};
    if (takt::is_ok(status)) {
        status = add_custom_items_command(context);
    }
    if (takt::is_ok(status)) {
        status = add_history_command(context);
    }
    return status;
}

}  // namespace house::cli
