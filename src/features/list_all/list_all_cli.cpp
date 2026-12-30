// `housewerk list-all [PATH] [--json] [--totals-only]`: every file and folder under a path with its category and kind,
// as a stream of lines, then the totals. Reads only.

#include <memory>
#include <string>
#include <vector>

#include "cli/cli_context.hpp"
#include "cli/engine_setup.hpp"
#include "cli/path_argument.hpp"
#include "core/text.hpp"
#include "features/list_all/list_all.hpp"
#include "features/list_all/list_all_cli.hpp"
#include "features/list_all/list_all_format.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

struct ListAllArguments final {
    std::string path;
    bool json{false};
    bool totals_only{false};
};

[[nodiscard]] takt::Status parse(const CliContext& context, const takt::CommandArguments& arguments,
                                 ListAllArguments& parsed) {
    parsed.json = arguments.has_flag("json");
    parsed.totals_only = arguments.has_flag("totals-only");
    const std::size_t known{(parsed.json ? 1U : 0U) + (parsed.totals_only ? 1U : 0U)};
    const std::size_t positionals{arguments.positional_count()};
    const std::size_t options{arguments.tokens().size() - positionals};
    if ((known != options) || (positionals > 1U)) {
        context.error(tr("error: list-all takes [PATH] [--json] [--totals-only]"));
        return takt::Status::kInvalidArgument;
    }
    const std::string given{(positionals == 1U) ? std::string{arguments.positional(0U).value_or("")}
                                                : default_folder_argument()};
    parsed.path = absolute_path_argument(given);
    if (parsed.path.empty()) {
        context.error(fill(tr("error: list-all: \"{0}\" is not a usable path"), {given}));
        return takt::Status::kInvalidArgument;
    }
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status run_list_all(CliContext& context, const takt::CommandArguments& arguments,
                                        const takt::CommandOutput& out) {
    ListAllArguments parsed{};
    takt::Status status{parse(context, arguments, parsed)};
    if (!takt::is_ok(status)) {
        return status;
    }
    // The catalog gives the categories; without one (the engine failed to open, which has said why) everything is
    // "none".
    const std::unique_ptr<core::Session> session{open_session(core::SessionOptions{}, context)};
    const std::vector<core::Item> no_items{};
    const std::vector<core::TargetUser> no_users{};
    const list_all::CategoryIndex index{(session != nullptr) ? session->items() : no_items,
                                        (session != nullptr) ? session->catalog().users : no_users};
    list_all::ListOptions options{};
    options.cancel = context.cancel;
    if (!parsed.totals_only) {
        const bool json{parsed.json};
        options.on_entry = [&out, json](const list_all::ListEntry& entry) {
            out.line(json ? list_all::render_entry_json(entry) : list_all::render_entry_text(entry));
        };
    }
    if (context.terminal.output && !parsed.json) {
        context.error(fill(tr("Listing {0}..."), {parsed.path}));
    }
    list_all::Totals totals{};
    status = list_all::list_all(parsed.path, index, options, totals);
    if (status == takt::Status::kNotFound) {
        context.error(fill(tr("error: list-all: {0} is not a folder"), {parsed.path}));
        return status;
    }
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: list-all: {0} cannot be read"), {parsed.path}));
        return status;
    }
    if (parsed.json) {
        out.line(list_all::render_totals_json(parsed.path, totals));
    } else {
        out.write(list_all::render_totals_text(parsed.path, totals));
    }
    if (totals.cancelled) {
        context.set_outcome(ExitCode::kCancelled);
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_list_all_commands(CliContext& context) noexcept {
    return context.commands.add(
        "list-all", tr("Lists every file and folder with its category and kind, and the totals"),
        tr("[PATH] [--json] [--totals-only]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_list_all(context, arguments, out);
        });
}

}  // namespace house::cli
