#include "gui/settings_view.hpp"

#include <utility>

#include "core/catalog/catalog.hpp"
#include "core/catalog/item_json.hpp"
#include "core/guards/exclusions.hpp"
#include "core/text.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kMaxShownText{60U};

[[nodiscard]] std::string shortened(const std::string& text) {
    std::string shown{text.substr(0U, kMaxShownText)};
    if (text.size() > kMaxShownText) {
        shown += "...";
    }
    return shown;
}

[[nodiscard]] bool has_dot_dot_component(const std::string_view path) noexcept {
    bool found{false};
    std::size_t start{0U};
    while (!found && (start <= path.size())) {
        std::size_t end{path.find('/', start)};
        if (end == std::string_view::npos) {
            end = path.size();
        }
        found = path.substr(start, end - start) == "..";
        start = end + 1U;
    }
    return found;
}

}  // namespace

TextCheck check_exclusions(const std::string_view text, const platform::UserEnvironment& environment) {
    TextCheck check{};
    if (text.size() > kMaxExclusionsText) {
        check.valid = false;
        check.problems.push_back(
            Problem{0U, {}, std::string{tr("the text is larger than 1 MiB: the engine would not read it")}});
        return check;
    }
    const core::Exclusions parsed{core::Exclusions::parse(text, environment)};
    check.entries = parsed.paths().size() + parsed.items().size();
    for (const core::IgnoredLine& line : parsed.ignored()) {
        check.problems.push_back(
            Problem{line.line, line.text, fill(tr("{0} (the engine would ignore this line)"), {line.reason})});
    }
    check.valid = check.problems.empty();
    return check;
}

TextCheck check_custom_items(const std::string_view text, const core::Registries& registries,
                             const platform::UserEnvironment& environment) {
    TextCheck check{};
    if (text.size() > kMaxCustomItemsText) {
        check.valid = false;
        check.problems.push_back(
            Problem{0U, {}, std::string{tr("the text is larger than 4 MiB: the engine would not read it")}});
        return check;
    }
    core::ItemTemplates templates{};
    std::vector<core::LoadIssue> issues{};
    const takt::Status status{core::load_templates(text, "custom-items.json", true, registries, templates, issues)};
    check.valid = takt::is_ok(status);
    check.entries = templates.items.size();
    for (core::LoadIssue& issue : issues) {
        check.valid = false;
        check.problems.push_back(Problem{0U, std::move(issue.item_id), std::move(issue.message)});
    }
    if (!takt::is_ok(status) && issues.empty()) {
        check.problems.push_back(Problem{0U, {}, std::string{tr("the file could not be read as custom items")}});
    }
    for (const core::Item& item : templates.items) {
        std::string problem{};
        if (!takt::is_ok(core::check_custom_paths(item, environment, nullptr, problem))) {
            check.valid = false;
            check.problems.push_back(Problem{0U, item.id, std::move(problem)});
        }
    }
    return check;
}

FolderCheck check_project_folder(const std::string_view typed, const platform::UserEnvironment& environment,
                                 const std::vector<std::string>& existing) {
    FolderCheck check{};
    std::size_t first{0U};
    std::size_t last{typed.size()};
    while ((first < last) && ((typed[first] == ' ') || (typed[first] == '\t'))) {
        ++first;
    }
    while ((last > first) && ((typed[last - 1U] == ' ') || (typed[last - 1U] == '\t'))) {
        --last;
    }
    const std::string_view trimmed{typed.substr(first, last - first)};
    if (trimmed.empty()) {
        check.problem = std::string{tr("type a folder")};
    } else if (trimmed.find_first_of("\r\n") != std::string_view::npos) {
        check.problem = std::string{tr("a folder is one line")};
    } else if (has_dot_dot_component(trimmed)) {
        check.problem = std::string{tr("a folder without \"..\"")};
    } else {
        const Expected<std::string> expanded{platform::expand_path(trimmed, environment)};
        if (!expanded.has_value()) {
            check.problem = (expanded.status() == takt::Status::kNotFound)
                                ? std::string{tr("a variable in it is not set")}
                                : std::string{tr("use a full path, or one starting with ~")};
        } else if (expanded.value() == "/") {
            check.problem = std::string{tr("the root folder is not a project folder")};
        } else if (expanded.value().find_first_of("*?[") != std::string::npos) {
            check.problem = std::string{tr("a folder, not a pattern")};
        } else {
            check.path = expanded.value();
            for (const std::string& folder : existing) {
                if (folder == check.path) {
                    check.problem = std::string{tr("already in the list")};
                    break;
                }
            }
        }
    }
    return check;
}

std::string problem_text(const Problem& problem) {
    std::string text{};
    if (problem.line != 0U && !problem.where.empty()) {
        text =
            fill(tr("line {0} ({1}): {2}"), {std::to_string(problem.line), shortened(problem.where), problem.message});
    } else if (problem.line != 0U) {
        text = fill(tr("line {0}: {1}"), {std::to_string(problem.line), problem.message});
    } else if (!problem.where.empty()) {
        text = fill(tr("{0}: {1}"), {shortened(problem.where), problem.message});
    } else {
        // The problem is about the text as a whole.
        text = problem.message;
    }
    return text;
}

}  // namespace house::gui
