#include "cli/cli_context.hpp"
int alpha_value() noexcept;
namespace house::cli {
takt::Status register_alpha_commands(CliContext& context) noexcept {
    context.names.emplace_back("alpha" + std::to_string(alpha_value()));
    return takt::Status::kOk;
}
}  // namespace house::cli
