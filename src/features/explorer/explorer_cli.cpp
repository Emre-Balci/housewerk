// `housewerk explore [PATH] [--depth=N] [--top=N] [--items] [--json]`: what fills a folder, as a size tree in the
// terminal. Reads only.

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cli/cli_context.hpp"
#include "cli/engine_setup.hpp"
#include "cli/path_argument.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"
#include "features/explorer/explorer.hpp"
#include "features/explorer/explorer_cli.hpp"
#include "features/explorer/explorer_format.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kDefaultDepth{2U};
constexpr std::size_t kMaxDepth{64U};
constexpr std::size_t kDefaultTop{10U};

struct ExploreArguments final {
    std::string path;
    std::size_t depth{kDefaultDepth};
    std::size_t top{kDefaultTop};
    bool items{false};
    bool json{false};
};

[[nodiscard]] takt::Status parse(const CliContext& context, const takt::CommandArguments& arguments,
                                 ExploreArguments& parsed) {
    std::size_t known{0U};
    const takt::Result<std::size_t> depth{arguments.unsigned_option<std::size_t>("depth", kDefaultDepth)};
    const takt::Result<std::size_t> top{arguments.unsigned_option<std::size_t>("top", kDefaultTop)};
    known += arguments.option("depth").has_value() ? 1U : 0U;
    known += arguments.option("top").has_value() ? 1U : 0U;
    parsed.items = arguments.has_flag("items");
    parsed.json = arguments.has_flag("json");
    known += (parsed.items ? 1U : 0U) + (parsed.json ? 1U : 0U);
    const std::size_t positionals{arguments.positional_count()};
    const std::size_t options{arguments.tokens().size() - positionals};
    if (!depth.has_value() || !top.has_value() || (depth.value() > kMaxDepth) || (top.value() == 0U) ||
        (top.value() > explorer::kMaxTop) || (known != options) || (positionals > 1U)) {
        context.error(fill(tr("error: explore takes [PATH] [--depth=0..{0}] [--top=1..{1}] [--items] [--json]"),
                           {std::to_string(kMaxDepth), std::to_string(explorer::kMaxTop)}));
        return takt::Status::kInvalidArgument;
    }
    parsed.depth = depth.value();
    parsed.top = top.value();
    const std::string given{(positionals == 1U) ? std::string{arguments.positional(0U).value_or("")}
                                                : default_folder_argument()};
    parsed.path = absolute_path_argument(given);
    if (parsed.path.empty()) {
        context.error(fill(tr("error: explore: \"{0}\" is not a usable path"), {given}));
        return takt::Status::kInvalidArgument;
    }
    return takt::Status::kOk;
}

/// Appends the catalog items that cover the folder or lie inside it.
void add_items(const CliContext& context, const std::string& path, std::string& text) {
    const std::unique_ptr<core::Session> session{open_session(core::SessionOptions{}, context)};
    if (session == nullptr) {
        return;
    }
    std::vector<explorer::CatalogMatch> matches{};
    for (explorer::CatalogMatch& match : explorer::catalog_matches(path, session->items(), session->catalog().users)) {
        if (explorer::present(match)) {
            matches.push_back(std::move(match));
        }
    }
    if (matches.empty()) {
        text += std::string{tr("No catalog item covers this folder or lies inside it.")} + "\n";
        return;
    }
    for (const explorer::CatalogMatch& match : matches) {
        text += fill((match.relation == explorer::Relation::kCovers) ? tr("Covered by the item {0} ({1})")
                                                                     : tr("Holds the item {0} ({1})"),
                     {match.item_name, match.item_id}) +
                "\n";
    }
}

[[nodiscard]] takt::Status run_explore(CliContext& context, const takt::CommandArguments& arguments,
                                       const takt::CommandOutput& out) {
    ExploreArguments parsed{};
    takt::Status status{parse(context, arguments, parsed)};
    if (!takt::is_ok(status)) {
        return status;
    }
    explorer::ExploreOptions options{};
    options.top_folders = std::max(parsed.top, std::size_t{30U});
    options.top_files = options.top_folders;
    options.cancel = context.cancel;
    options.swap_files = explorer::read_swap_files();
    if (context.terminal.output && !parsed.json) {
        context.error(fill(tr("Exploring {0}..."), {parsed.path}));
    }
    explorer::ExploreResult result{};
    status = explorer::explore(parsed.path, options, result);
    if (status == takt::Status::kNotFound) {
        context.error(fill(tr("error: explore: {0} is not a folder"), {parsed.path}));
        return status;
    }
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: explore: {0} cannot be read"), {parsed.path}));
        return status;
    }
    const std::vector<explorer::ExplorerRow> rows{explorer::flatten(result, parsed.depth, parsed.top)};
    if (parsed.json) {
        out.line(explorer::render_json(result, rows));
    } else {
        std::string text{explorer::render_text(result, rows)};
        if (parsed.items) {
            add_items(context, parsed.path, text);
        }
        out.write(text);
    }
    if (result.cancelled) {
        context.set_outcome(ExitCode::kCancelled);
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_explorer_commands(CliContext& context) noexcept {
    return context.commands.add(
        "explore", tr("Shows what fills a folder, biggest first"),
        tr("[PATH] [--depth=N] [--top=N] [--items] [--json]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_explore(context, arguments, out);
        });
}

}  // namespace house::cli
