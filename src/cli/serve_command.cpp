#include "cli/serve_command.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "cli/engine_setup.hpp"
#include "core/text.hpp"
#include "platform/expected.hpp"
#include "platform/spawn.hpp"
#include "server/serve.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

/// Reads the options of serve into @p options. @return false with @p error for anything else.
[[nodiscard]] bool read_options(const takt::CommandArguments& arguments, core::SessionOptions& options,
                                std::string& error) {
    bool stdio{false};
    bool valid{true};
    for (const std::string_view token : arguments.tokens()) {
        if (token == "--stdio") {
            stdio = true;
        } else if (token == "--all-users") {
            options.all_users = true;
        } else if (token.substr(0U, 7U) == "--user=") {
            std::string_view names{token.substr(7U)};
            // Each pass takes one name and its comma.
            while (!names.empty()) {
                const std::size_t comma{names.find(',')};
                options.users.emplace_back(names.substr(0U, comma));
                names.remove_prefix((comma == std::string_view::npos) ? names.size() : (comma + 1U));
            }
        } else if (token.substr(0U, 15U) == "--custom-items=") {
            options.custom_items_file = std::string{token.substr(15U)};
        } else {
            error = fill(tr("unknown argument {0}"), {token});
            valid = false;
            break;
        }
    }
    if (valid && !stdio) {
        error = std::string{tr("serve talks over stdin and stdout: give --stdio")};
        valid = false;
    }
    if (valid && options.all_users && !options.users.empty()) {
        error = std::string{tr("--user and --all-users exclude each other")};
        valid = false;
    }
    return valid;
}

}  // namespace

takt::Status add_serve_command(CliContext& context) noexcept {
    return context.commands.add(
        "serve", tr("Serves the engine to a window over stdin and stdout (JSON Lines)"),
        "--stdio [--user=U,.. | --all-users] [--custom-items=FILE]",
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            static_cast<void>(out);
            core::SessionOptions options{};
            std::string error{};
            if (!read_options(arguments, options, error)) {
                context.error(fill(tr("error: serve: {0}"), {error}));
                return takt::Status::kInvalidArgument;
            }
            const std::unique_ptr<core::Session> session{open_session(std::move(options), context)};
            if (session == nullptr) {
                return takt::Status::kPermissionDenied;
            }
            const Expected<std::string> self{platform::self_executable()};
            return server::serve_stdio(*session, self.has_value() ? self.value() : std::string{}, context.cancel);
        });
}

}  // namespace house::cli
