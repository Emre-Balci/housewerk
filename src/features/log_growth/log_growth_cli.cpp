// `housewerk log-growth [--top=N]` (docs/FEATURES.md, 9, item 7): which logs and journals grow fastest, the limits in
// force, and the journald and logrotate limits to set. It changes nothing but its own samples file.

#include "features/log_growth/log_growth_cli.hpp"

#include <unistd.h>

#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/store/locations.hpp"
#include "core/text.hpp"
#include "features/log_growth/log_growth_format.hpp"
#include "features/log_growth/log_limits.hpp"
#include "platform/environment.hpp"
#include "platform/system_roots.hpp"
#include "platform/users.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::string_view kSamplesName{"log-sizes.txt"};

/// @return where this account keeps the samples: the system's state folder for root, else the user's; empty when
///         the account cannot be found.
[[nodiscard]] std::string samples_file(const bool root) {
    const platform::SystemRoots roots{};
    std::string folder{};
    if (root) {
        folder = core::system_locations(roots).state_dir;
    } else {
        const Expected<std::vector<platform::Account>> accounts{platform::read_accounts(roots)};
        const platform::Account* const account{
            accounts.has_value() ? platform::find_account(accounts.value(), platform::current_identity().effective_uid)
                                 : nullptr};
        if (account != nullptr) {
            const Expected<platform::UserEnvironment> environment{platform::make_user_environment(
                account->name, account->home, platform::process_variables(), std::string_view{})};
            if (environment.has_value()) {
                folder = core::user_locations(environment.value()).state_dir;
            }
        }
    }
    return folder.empty() ? std::string{} : folder + "/" + std::string{kSamplesName};
}

[[nodiscard]] takt::Status run_log_growth(CliContext& context, const takt::CommandArguments& arguments,
                                          const takt::CommandOutput& out) {
    const takt::Result<std::size_t> top{arguments.unsigned_option<std::size_t>("top", loggrowth::kDefaultTop)};
    const std::size_t known{arguments.option("top").has_value() ? 1U : 0U};
    if ((known != arguments.tokens().size()) || !top.has_value() || (top.value() == 0U) ||
        (top.value() > loggrowth::kMaxTop)) {
        context.error(std::string{tr("error: log-growth takes [--top=N] (N from 1 to 500)")});
        return takt::Status::kInvalidArgument;
    }
    loggrowth::CheckOptions options{};
    options.root = ::geteuid() == 0U;
    options.now = core::wall_now();
    options.samples_file = samples_file(options.root);
    const loggrowth::Report report{loggrowth::check(options)};
    std::string text{loggrowth::render_text(report, top.value())};
    if (!text.empty() && (text.back() == '\n')) {
        text.pop_back();
    }
    out.line(text);
    if (!options.root && (report.unreadable > 0U)) {
        context.want_root(fill(tr("{0} log folders or files could not be read."), {std::to_string(report.unreadable)}));
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_log_growth_commands(CliContext& context) noexcept {
    return context.commands.add(
        "log-growth",
        tr("Shows which logs and journals grow fastest, and the journald and logrotate limits to set (changes "
           "nothing)"),
        tr("[--top=N]"), [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_log_growth(context, arguments, out);
        });
}

}  // namespace house::cli
