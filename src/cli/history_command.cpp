// `housewerk history`: what past cleans freed, newest first.

#include <memory>
#include <string>

#include "cli/engine_setup.hpp"
#include "cli/history_render.hpp"
#include "cli/store_commands.hpp"
#include "cli/store_support.hpp"
#include "core/store/history.hpp"
#include "core/text.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] takt::Status run_history(const CliContext& context, const takt::CommandArguments& arguments,
                                       const takt::CommandOutput& out) {
    SimpleSpec spec{};
    spec.json = true;
    spec.last = true;
    SimpleArguments parsed{};
    std::string error{};
    takt::Status status{parse_simple_arguments(arguments.tokens(), spec, parsed, error)};
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: history: {0}"), {error}));
        return status;
    }
    std::size_t count{kDefaultHistoryCount};
    if (parsed.has_last && !parse_last(parsed.last_text, count)) {
        context.error(
            fill(tr("error: history: --last needs a number from 1 to {0}"), {std::to_string(kMaxHistoryCount)}));
        return takt::Status::kInvalidArgument;
    }
    std::unique_ptr<core::Session> session{open_session(core::SessionOptions{}, context)};
    if (session == nullptr) {
        return takt::Status::kSystemError;
    }
    const core::History history{session->locations().history_file};
    std::uint64_t skipped{0U};
    const Expected<std::vector<core::HistoryEntry>> entries{history.read(&skipped)};
    if (!entries.has_value()) {
        context.error(fill(tr("error: the history ({0}) cannot be read"), {history.file()}));
        return takt::Status::kSystemError;
    }
    if (skipped > 0U) {
        context.error(
            fill(tr("note: {0} line(s) of the history could not be read and are left out"), {std::to_string(skipped)}));
    }
    const std::vector<core::HistoryEntry> shown{newest_first(entries.value(), count)};
    if (parsed.json) {
        const std::string json{render_history_json(shown)};
        if (json.empty()) {
            context.error(tr("error: the result could not be written as JSON"));
            return takt::Status::kSystemError;
        }
        out.line(json);
    } else {
        out.write(render_history_text(shown, context.terminal.width));
    }
    status = takt::Status::kOk;
    return status;
}

}  // namespace

takt::Status add_history_command(CliContext& context) noexcept {
    return context.commands.add(
        "history", tr("Shows what past cleans freed, newest first"), "[--json] [--last=N]",
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_history(context, arguments, out);
        });
}

}  // namespace house::cli
