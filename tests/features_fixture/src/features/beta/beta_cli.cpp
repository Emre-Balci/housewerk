#include "cli/cli_context.hpp"
namespace house::cli {
takt::Status register_beta_commands(CliContext& context) noexcept {
    context.names.emplace_back("beta");
    return takt::Status::kOk;
}
}  // namespace house::cli
