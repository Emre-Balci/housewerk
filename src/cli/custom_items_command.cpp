// `housewerk custom-items check|edit`: the user's own items, checked as the engine would load them.

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "cli/engine_setup.hpp"
#include "cli/store_commands.hpp"
#include "cli/store_support.hpp"
#include "core/catalog/catalog.hpp"
#include "core/json_text.hpp"
#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "platform/users.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kMaxCustomItemsBytes{std::size_t{4U} << 20U};
[[nodiscard]] std::string_view usage_text() noexcept {
    return tr("check [--json] | edit");
}
constexpr std::string_view kEmptyFile{"{\"schema\": 1, \"items\": []}\n"};

/// What `check` says about one item.
struct ItemReport final {
    std::string id;
    std::string problem;  ///< empty: ok
};

/// What `check` says about one file.
struct FileReport final {
    std::string file;
    bool system{false};
    bool exists{false};
    std::vector<ItemReport> items;
    std::vector<std::string> problems;  ///< about the file as a whole, or an item that could not be told apart
};

/// Checks @p file: loads it as the engine does and checks the paths of each valid item for each owner in @p owners.
[[nodiscard]] FileReport check_file(const core::Session& session, const std::string& file, const bool system,
                                    const std::vector<const core::TargetUser*>& owners) {
    FileReport report{};
    report.file = file;
    report.system = system;
    const Expected<std::string> text{core::read_small_file(file, kMaxCustomItemsBytes)};
    if (!text.has_value()) {
        if (text.status() != takt::Status::kNotFound) {
            report.exists = true;
            report.problems.emplace_back(tr("the file cannot be read"));
        }
        return report;
    }
    report.exists = true;
    core::ItemTemplates templates{};
    std::vector<core::LoadIssue> issues{};
    static_cast<void>(core::load_templates(text.value(), file, true, session.registries(), templates, issues));
    for (const core::Item& item : templates.items) {
        ItemReport entry{item.id, {}};
        for (std::size_t index{0U}; entry.problem.empty() && (index < owners.size()); ++index) {
            std::string problem{};
            if (!takt::is_ok(core::check_custom_paths(item, owners[index]->environment, &session.guards(), problem))) {
                entry.problem = fill(tr("{0} (for {1})"), {problem, owners[index]->account.name});
            }
        }
        report.items.push_back(std::move(entry));
    }
    for (const core::LoadIssue& issue : issues) {
        if (issue.item_id.empty()) {
            report.problems.push_back(issue.message);
        } else {
            report.items.push_back(ItemReport{issue.item_id, issue.message});
        }
    }
    return report;
}

[[nodiscard]] bool has_problem(const std::vector<FileReport>& reports) {
    for (const FileReport& report : reports) {
        if (!report.problems.empty()) {
            return true;
        }
        for (const ItemReport& item : report.items) {
            if (!item.problem.empty()) {
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] std::string check_text(const std::vector<FileReport>& reports) {
    std::string text{};
    for (const FileReport& report : reports) {
        if (!report.exists) {
            continue;
        }
        text += fill(report.system ? tr("{0} (system)") : tr("{0} (yours)"), {report.file}) + "\n";
        for (const std::string& problem : report.problems) {
            text += fill(tr("  problem: {0}"), {problem}) + "\n";
        }
        for (const ItemReport& item : report.items) {
            text += "  " + item.id + "  " +
                    (item.problem.empty() ? std::string{tr("ok")} : fill(tr("problem: {0}"), {item.problem})) + "\n";
        }
        if (report.problems.empty() && report.items.empty()) {
            text += std::string{tr("  no items")} + "\n";
        }
    }
    if (text.empty()) {
        text = std::string{tr("No custom-items file. Make one with: housewerk custom-items edit")} + "\n";
    }
    return text;
}

[[nodiscard]] std::string check_json(const std::vector<FileReport>& reports) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("ok");
        writer.boolean(!has_problem(reports));
        writer.key("files");
        writer.begin_array();
        for (const FileReport& report : reports) {
            writer.begin_object();
            writer.key("file");
            writer.string(report.file);
            writer.key("scope");
            writer.string(report.system ? "system" : "user");
            writer.key("exists");
            writer.boolean(report.exists);
            writer.key("problems");
            writer.begin_array(takt::JsonLayout::kInline);
            for (const std::string& problem : report.problems) {
                writer.string(problem);
            }
            writer.end_array();
            writer.key("items");
            writer.begin_array();
            for (const ItemReport& item : report.items) {
                writer.begin_object();
                writer.key("id");
                writer.string(item.id);
                writer.key("status");
                writer.string(item.problem.empty() ? "ok" : "problem");
                writer.key("message");
                writer.string(item.problem);
                writer.end_object();
            }
            writer.end_array();
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    });
}

[[nodiscard]] takt::Status run_check(CliContext& context, const SimpleArguments& arguments,
                                     const takt::CommandOutput& out) {
    std::unique_ptr<core::Session> session{open_session(core::SessionOptions{}, context)};
    if (session == nullptr) {
        return takt::Status::kSystemError;
    }
    std::vector<const core::TargetUser*> everyone{};
    for (const core::TargetUser& user : session->catalog().users) {
        everyone.push_back(&user);
    }
    std::vector<FileReport> reports{};
    // The system's file makes items for every target user; each user's own file only for that user.
    reports.push_back(
        check_file(*session, core::system_locations(platform::SystemRoots{}).custom_items_file, true, everyone));
    for (const core::TargetUser& user : session->catalog().users) {
        reports.push_back(check_file(*session, core::user_locations(user.environment).custom_items_file, false,
                                     std::vector<const core::TargetUser*>{&user}));
    }
    if (arguments.json) {
        const std::string json{check_json(reports)};
        if (json.empty()) {
            context.error(tr("error: the result could not be written as JSON"));
            return takt::Status::kSystemError;
        }
        out.line(json);
    } else {
        out.write(check_text(reports));
    }
    if (has_problem(reports)) {
        context.set_outcome(ExitCode::kPartial);
    }
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status run_edit(const CliContext& context, const takt::CommandOutput& out) {
    std::unique_ptr<core::Session> session{open_session(core::SessionOptions{}, context)};
    if (session == nullptr) {
        return takt::Status::kSystemError;
    }
    const std::string file{session->locations().custom_items_file};
    const takt::Status status{edit_store_file(context, file, kEmptyFile, platform::current_identity().is_root())};
    if (takt::is_ok(status)) {
        out.line(fill(tr("Saved {0}. Check it with: housewerk custom-items check"), {file}));
    }
    return status;
}

[[nodiscard]] takt::Status run_custom_items(CliContext& context, const takt::CommandArguments& arguments,
                                            const takt::CommandOutput& out) {
    const takt::Span<const std::string_view> tokens{arguments.tokens()};
    if (tokens.empty()) {
        context.error(fill(tr("error: custom-items: say what to do: {0}"), {usage_text()}));
        return takt::Status::kInvalidArgument;
    }
    const std::string_view action{tokens[0U]};
    SimpleSpec spec{};
    if (action == "check") {
        spec.json = true;
    } else if (action != "edit") {
        context.error(fill(tr("error: custom-items: unknown action \"{0}\" ({1})"), {action, usage_text()}));
        return takt::Status::kInvalidArgument;
    } else {
        // edit: no arguments.
    }
    SimpleArguments parsed{};
    std::string error{};
    const takt::Span<const std::string_view> rest{tokens.data() + 1U, tokens.size() - 1U};
    const takt::Status status{parse_simple_arguments(rest, spec, parsed, error)};
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: custom-items {0}: {1}"), {action, error}));
        return status;
    }
    return (action == "check") ? run_check(context, parsed, out) : run_edit(context, out);
}

}  // namespace

takt::Status add_custom_items_command(CliContext& context) noexcept {
    return context.commands.add(
        "custom-items", tr("Checks or edits your own items (custom-items.json)"), usage_text(),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_custom_items(context, arguments, out);
        });
}

}  // namespace house::cli
