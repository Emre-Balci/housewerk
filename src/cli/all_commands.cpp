#include "cli/all_commands.hpp"

#include <string>

#include "cli/engine_commands.hpp"
#include "cli/serve_command.hpp"
#include "cli/store_commands.hpp"
#include "cli/summary_command.hpp"
#if HOUSE_TUI
#include "cli/tui_command.hpp"
#endif
#include "cli/worker_command.hpp"
#include "core/app_info.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"

namespace house::cli {

using core::tr;

namespace {

/// `version`: two lines of text, or with --json one object. Anything else is a bad argument.
[[nodiscard]] takt::Status print_version(const std::string_view program_name, const bool light,
                                         const takt::CommandArguments& arguments, const takt::CommandOutput& out) {
    const bool json{arguments.has_flag("json")};
    if ((arguments.tokens().size() != (json ? 1U : 0U))) {
        out.line(std::string_view{tr("error: version takes only --json")});
        return takt::Status::kInvalidArgument;
    }
    if (json) {
        const std::string text{house::core::write_json(2U, [program_name, light](takt::JsonWriter& writer) {
            writer.begin_object();
            writer.key("schema");
            writer.unsigned_number(1U);
            writer.key("program");
            writer.string(program_name);
            writer.key("version");
            writer.string(house::core::version());
            writer.key("taktwerk");
            writer.string(house::core::takt_version());
            writer.key("light");
            writer.boolean(light);
            writer.end_object();
        })};
        out.line(text);
        return takt::Status::kOk;
    }
    std::string text{program_name};
    text += ' ';
    text += house::core::version();
    if (light) {
        text += tr(" (core features, for Linux 3.10 and newer)");
    }
    text += "\n" + std::string{tr("built on taktwerk ")};
    text += house::core::takt_version();
    out.line(text);
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_all_commands(CliContext& context, const std::string_view program_name) noexcept {
    const bool light{context.light};
    takt::Status status{context.commands.add(
        "version", tr("Prints the version and the version of taktwerk it was built with"), "[--json]",
        [program_name, light](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return print_version(program_name, light, arguments, out);
        })};
    if (takt::is_ok(status)) {
        status = add_worker_command(context);
    }
    if (takt::is_ok(status)) {
        status = add_serve_command(context);
    }
    if (takt::is_ok(status)) {
        status = add_scan_command(context);
    }
    if (takt::is_ok(status)) {
        status = add_clean_commands(context);
    }
    if (takt::is_ok(status)) {
        status = add_store_commands(context);
    }
    if (takt::is_ok(status)) {
        status = add_interactive_command(context);
    }
    if (takt::is_ok(status)) {
        status = add_summary_command(context);
    }
    if (takt::is_ok(status)) {
        status = register_feature_commands(context);
    }
#if HOUSE_TUI
    // Last: it lists the other commands when there is no terminal.
    if (takt::is_ok(status)) {
        status = add_tui_command(context, program_name);
    }
#endif
    return status;
}

}  // namespace house::cli
