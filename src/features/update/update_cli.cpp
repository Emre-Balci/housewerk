// `housewerk update-check [--json]`: asks GitHub now whether a newer Housewerk exists. The user started it, so it runs
// even when the setting for the weekly check in the window is off, and also as root. It never downloads or installs.
// Exit code 0 when this is the latest release (or when the build has no update check: the package manager updates
// Housewerk), 1 when a newer one exists or no answer could be had, 2 for a bad option.

#include <string>
#include <string_view>

#include "cli/cli_context.hpp"
#include "core/app_info.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"
#include "features/update/update.hpp"
#include "features/update/update_cli.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] std::string render_json(const update::CheckResult& result) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("current");
        writer.string(result.current);
        writer.key("latest");
        writer.string(result.latest);
        writer.key("newer");
        writer.boolean(result.outcome == update::Outcome::kNewer);
        writer.key("url");
        writer.string(result.url);
        writer.key("error");
        writer.string((result.outcome == update::Outcome::kFailed || result.outcome == update::Outcome::kNotBuilt)
                          ? result.message
                          : std::string{});
        writer.end_object();
    });
}

[[nodiscard]] takt::Status run_update_check(CliContext& context, const takt::CommandArguments& arguments,
                                            const takt::CommandOutput& out) {
    const bool json{arguments.has_flag("json")};
    const std::size_t options{arguments.tokens().size() - arguments.positional_count()};
    if ((arguments.positional_count() != 0U) || (options != (json ? 1U : 0U))) {
        context.error(tr("error: update-check takes only --json"));
        return takt::Status::kInvalidArgument;
    }
    const update::CheckResult result{update::check_online(core::version())};
    // 1 for a newer version and for no answer alike (the message and the JSON `error` tell which); a Status would map
    // GitHub's 404 to 2, which is for bad options.
    if ((result.outcome == update::Outcome::kNewer) || (result.outcome == update::Outcome::kFailed)) {
        context.set_outcome(ExitCode::kPartial);
    }
    if (json) {
        out.line(render_json(result));
    } else if (result.outcome == update::Outcome::kFailed) {
        context.error(fill(tr("error: update-check: {0}"), {result.message}));
    } else {
        out.line(result.message);
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_update_commands(CliContext& context) noexcept {
    return context.commands.add(
        "update-check", tr("Asks GitHub whether a newer Housewerk exists (exit code 1 when one does)"), "[--json]",
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_update_check(context, arguments, out);
        });
}

}  // namespace house::cli
