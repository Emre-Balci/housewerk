// The fixture's stand-ins for taktwerk's Status and Housewerk's CliContext.
#ifndef FIXTURE_CLI_CONTEXT_HPP
#define FIXTURE_CLI_CONTEXT_HPP

#include <string>
#include <vector>

namespace takt {
enum class Status { kOk, kInvalidArgument };
constexpr bool is_ok(const Status status) noexcept {
    return status == Status::kOk;
}
}  // namespace takt

namespace house::cli {
struct CliContext {
    std::vector<std::string> names;
};
takt::Status register_feature_commands(CliContext& context) noexcept;
}  // namespace house::cli

#endif
