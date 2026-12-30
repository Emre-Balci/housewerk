// `housewerk interactive`: the numbered text version of the window, for servers: scan, tick by number, plan, confirm,
// clean. The engine decides what is safe; this file only asks the person and passes the ticks on.

#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cli/engine_commands.hpp"
#include "cli/engine_run.hpp"
#include "cli/format.hpp"
#include "cli/interactive_state.hpp"
#include "cli/prompt.hpp"
#include "cli/render.hpp"
#include "cli/selection.hpp"
#include "core/engine/planner.hpp"
#include "core/store/settings.hpp"
#include "core/text.hpp"
#include "platform/output.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::string_view kPrompt{"housewerk> "};

/// The most commands read before the session ends by itself.
constexpr std::uint32_t kMaxCommands{1000U};
/// The longest line read at the prompt.
constexpr std::size_t kMaxLine{256U};

/// What the person sees and ticks: the scanned list of one session.
class Screen final {
public:
    Screen(const core::Session& session, CliContext& context, const takt::CommandOutput& out, core::Settings settings)
        : session_{&session}, context_{&context}, out_{&out}, settings_{std::move(settings)} {}

    /// Scans every item and builds the list; ticks are those of the settings on the first call and the ones the
    /// person set after that. @return false when the scan was cancelled.
    [[nodiscard]] bool scan(const bool first) {
        std::vector<std::size_t> kept{};
        if (first) {
            kept = indexes_ticked(session_->items(), settings_.checked, settings_.unchecked);
        } else {
            kept = ticked_items(rows_, ticks_);
        }
        std::vector<std::size_t> everything(session_->items().size());
        for (std::size_t index{0U}; index < everything.size(); ++index) {
            everything[index] = index;
        }
        std::vector<core::Measurement> measurements{};
        const bool complete{scan_indexes(*session_, everything, *context_, true, measurements)};
        if (context_->cancelled()) {
            return false;
        }
        if (!complete) {
            context_->error(tr("note: the scan took too long and was stopped: items not measured are marked as such"));
        }
        // The rows point into the measurements: replace both together.
        rows_.clear();
        measurements_ = std::move(measurements);
        rows_ = make_rows(session_->items(), measurements_);
        ticks_ = ticks_for_rows(rows_, kept);
        return true;
    }

    void show_list() const {
        out_->write(render_list(rows_, ticks_, context_->terminal.width));
    }

    /// Runs one command line. @return false when the session should end; @p status is then the result.
    [[nodiscard]] bool run(const std::string& line, takt::Status& status) {
        const PromptLine parsed{parse_prompt_line(line, rows_.size())};
        bool go_on{true};
        switch (parsed.command) {
            case PromptCommand::kEmpty:
                break;
            case PromptCommand::kToggle:
                toggle_positions(ticks_, parsed.positions);
                show_list();
                break;
            case PromptCommand::kAll:
                ticks_.assign(rows_.size(), true);
                show_list();
                break;
            case PromptCommand::kNone:
                ticks_.assign(rows_.size(), false);
                show_list();
                break;
            case PromptCommand::kGroup:
                group(parsed.group);
                break;
            case PromptCommand::kList:
                show_list();
                break;
            case PromptCommand::kPlan:
                status = show_plan();
                go_on = takt::is_ok(status);
                break;
            case PromptCommand::kClean:
                status = clean();
                go_on = takt::is_ok(status);
                break;
            case PromptCommand::kSave:
                save();
                break;
            case PromptCommand::kHelp:
                out_->write(help_text());
                break;
            case PromptCommand::kQuit:
                go_on = false;
                break;
            case PromptCommand::kInvalid:
            default:
                out_->line(parsed.message);
                break;
        }
        return go_on;
    }

    /// Whether the last clean left items that need attention (the exit code 1 on quitting).
    [[nodiscard]] bool needs_attention() const noexcept {
        return attention_;
    }

private:
    void group(const core::Group which) {
        if (toggle_group(ticks_, rows_, which) == 0U) {
            out_->line(fill(tr("There are no items in the group {0}."), {core::group_name(which)}));
        } else {
            show_list();
        }
    }

    /// Makes the plan of the ticked items; the person naming a package by ticking it makes the plan interactive.
    /// @return false when it could not be made (said already).
    [[nodiscard]] bool make(core::Plan& plan, core::EngineContext& engine_context) const {
        core::PlanOptions options{};
        options.interactive = true;
        engine_context = session_->engine_context(context_->cancel);
        Expected<core::Plan> made{core::make_plan(session_->items(), ticked_items(rows_, ticks_),
                                                  session_->registries(), session_->guards(), engine_context, options)};
        if (!made.has_value()) {
            context_->error(tr("error: the plan could not be made"));
            return false;
        }
        plan = made.take();
        return true;
    }

    /// @return kOk, or kSystemError when the plan could not be made (the session ends).
    [[nodiscard]] takt::Status show_plan() {
        if (ticked_items(rows_, ticks_).empty()) {
            out_->line(tr("Nothing is ticked."));
            return takt::Status::kOk;
        }
        core::Plan plan{};
        core::EngineContext engine_context{};
        if (!make(plan, engine_context)) {
            return takt::Status::kSystemError;
        }
        out_->write(render_plan_text(plan, session_->items()));
        return takt::Status::kOk;
    }

    /// @return kOk to go on; kInterrupted for Ctrl+C; another status ends the session.
    [[nodiscard]] takt::Status clean() {
        if (ticked_items(rows_, ticks_).empty()) {
            out_->line(tr("Nothing is ticked."));
            return takt::Status::kOk;
        }
        core::Plan plan{};
        core::EngineContext engine_context{};
        if (!make(plan, engine_context)) {
            return takt::Status::kSystemError;
        }
        out_->write(render_plan_text(plan, session_->items()));
        if (plan_work_count(plan) == 0U) {
            out_->line(tr("Nothing to clean."));
            return takt::Status::kOk;
        }
        const std::string question{fill(tr("Clean these {0} items, about {1}?"),
                                        {std::to_string(plan_work_count(plan)), format_bytes(plan.estimated_bytes())})};
        const Answer answer{confirm(question, *context_, *out_)};
        if (answer == Answer::kCancelled) {
            return takt::Status::kInterrupted;
        }
        if (answer != Answer::kYes) {
            out_->line(tr("Nothing done."));
            return takt::Status::kOk;
        }
        core::Summary summary{};
        takt::Status status{run_plan(*session_, plan, engine_context, summary)};
        if (!takt::is_ok(status)) {
            context_->error(fill(tr("error: the plan could not be carried out (it may have expired): {0}"),
                                 {takt::to_string(status)}));
            return takt::Status::kOk;
        }
        out_->write(render_summary_text(summary, session_->items(), context_->terminal.width));
        record_history_and_log(*session_, plan, summary, *context_);
        attention_ = std::any_of(summary.items.begin(), summary.items.end(), [](const core::ItemResult& result) {
            return core::outcome_needs_attention(result.outcome);
        });
        if (summary.cancelled) {
            return takt::Status::kInterrupted;
        }
        out_->line(tr("Scanning again."));
        status = scan(false) ? takt::Status::kOk : takt::Status::kInterrupted;
        if (takt::is_ok(status)) {
            show_list();
        }
        return status;
    }

    void save() {
        ticks_to_settings(rows_, ticks_, settings_);
        const takt::Status status{core::save_settings(session_->locations().settings_file, settings_)};
        if (takt::is_ok(status)) {
            out_->line(
                fill(tr("Saved to {0}: the next run starts with these ticks."), {session_->locations().settings_file}));
        } else {
            context_->error(
                fill(tr("error: the settings could not be written to {0}"), {session_->locations().settings_file}));
        }
    }

    const core::Session* session_;
    CliContext* context_;
    const takt::CommandOutput* out_;
    core::Settings settings_;
    std::vector<core::Measurement> measurements_;
    std::vector<ListRow> rows_;
    std::vector<bool> ticks_;
    bool attention_{false};
};

/// Reads and runs commands until the person quits, the input ends, Ctrl+C, or kMaxCommands lines were read.
[[nodiscard]] takt::Status command_loop(CliContext& context, Screen& screen, const takt::CommandOutput& out) {
    takt::Status status{takt::Status::kOk};
    bool go_on{true};
    for (std::uint32_t round{0U}; go_on && (round < kMaxCommands); ++round) {
        out.write(kPrompt);
        std::string line{};
        const takt::Status read{platform::read_line(STDIN_FILENO, kMaxLine, line)};
        if (context.cancelled()) {
            out.write("\n");
            status = takt::Status::kInterrupted;
            go_on = false;
        } else if (read == takt::Status::kInterrupted) {
            // A signal that is not Ctrl+C (a terminal resize): ask again.
        } else if (!takt::is_ok(read)) {
            // The end of the input (Ctrl+D) or an unreadable input: leave like `q`.
            out.write("\n");
            go_on = false;
        } else {
            go_on = screen.run(line, status);
        }
    }
    if (go_on) {
        context.error(fill(tr("note: {0} commands were read: leaving"), {std::to_string(kMaxCommands)}));
    }
    return status;
}

[[nodiscard]] takt::Status run_interactive(CliContext& context, const takt::CommandArguments& arguments,
                                           const takt::CommandOutput& out) {
    if (!context.terminal.input || !context.terminal.output) {
        context.error(tr("error: interactive needs a terminal"));
        return takt::Status::kInvalidArgument;
    }
    CommandOptions options{};
    std::string error{};
    takt::Status status{parse_command_options(CommandKind::kScan, arguments.tokens(), options, error)};
    if (takt::is_ok(status) &&
        (options.json || !options.groups.empty() || !options.tags.empty() || !options.mount.empty())) {
        error = std::string{tr("only --user, --all-users and --custom-items are understood")};
        status = takt::Status::kInvalidArgument;
    }
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: interactive: {0}"), {error}));
        return status;
    }
    const std::unique_ptr<core::Session> session{open_session_for(options, context, status)};
    if (session == nullptr) {
        return status;
    }
    report_issues(*session, context);

    core::Settings settings{};
    Expected<core::Settings> loaded{core::load_settings(session->locations().settings_file)};
    if (loaded.has_value()) {
        settings = loaded.take();
    } else {
        context.error(fill(
            tr("note: the settings file {0} cannot be read: starting from the default ticks (saving would replace it)"),
            {session->locations().settings_file}));
    }

    Screen screen{*session, context, out, std::move(settings)};
    if (!screen.scan(true)) {
        context.error(tr("cancelled"));
        return takt::Status::kInterrupted;
    }
    out.write("\n");
    screen.show_list();
    out.line(tr("Type h for help."));
    status = command_loop(context, screen, out);
    if (takt::is_ok(status) && screen.needs_attention()) {
        context.set_outcome(ExitCode::kPartial);
    }
    return status;
}

}  // namespace

takt::Status add_interactive_command(CliContext& context) noexcept {
    return context.commands.add(
        "interactive", tr("Lists what can be cleaned and lets you tick items by number, on a terminal"),
        tr("[--user=U,.. | --all-users] [--custom-items=FILE]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_interactive(context, arguments, out);
        });
}

}  // namespace house::cli
