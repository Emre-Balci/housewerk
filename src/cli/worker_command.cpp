#include "cli/worker_command.hpp"

#include <unistd.h>

#include <string>

#include "core/text.hpp"
#include "platform/output.hpp"
#include "server/worker.hpp"

namespace house::cli {

using core::tr;

namespace {

constexpr std::size_t kMaxRequest{std::size_t{64U} << 20U};

}  // namespace

takt::Status add_worker_command(CliContext& context) noexcept {
    return context.commands.add(
        "worker", tr("Internal: cleans one item as this account (Housewerk starts it as root)"), "--stdio",
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            if (!arguments.has_flag("stdio") || (arguments.tokens().size() != 1U)) {
                context.error(tr("error: worker is started by Housewerk itself, as: worker --stdio"));
                return takt::Status::kInvalidArgument;
            }
            std::string request{};
            const takt::Status status{platform::read_all(STDIN_FILENO, kMaxRequest, request)};
            if (takt::is_ok(status)) {
                out.line(server::serve_worker_request(request, core::SessionOptions{}, context.cancel));
            }
            return status;
        });
}

}  // namespace house::cli
