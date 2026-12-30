// `housewerk plan` and `housewerk clean`: choose items, make the plan the engine allows, print it, and (clean) carry it
// out once it is confirmed. The engine decides what is safe; this file only chooses the PlanOptions honestly.

#include <unistd.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cli/engine_commands.hpp"
#include "cli/engine_run.hpp"
#include "cli/format.hpp"
#include "cli/prompt.hpp"
#include "cli/render.hpp"
#include "cli/selection.hpp"
#include "core/clock.hpp"
#include "core/engine/cleaner.hpp"
#include "core/engine/planner.hpp"
#include "core/engine/snapshot.hpp"
#include "core/json_text.hpp"
#include "core/store/settings.hpp"
#include "core/text.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

/// The usage of plan and clean, in two parts (the extractor takes one literal per tr). The command registry keeps
/// the view, so the joined text lives as long as the program.
[[nodiscard]] std::string_view usage_text() {
    static const std::string text{
        std::string{
            tr("(--group=G,.. | --item=ID ... | --ticked) [--mount=PATH] [--dry-run] [--yes] [--trash | --no-trash]")} +
        " " + std::string{tr("[--snapshot] [--json] [--user=U,.. | --all-users] [--custom-items=FILE] [--scheduled]")}};
    return text;
}

/// The indexes of the items the options select. @return kOk, or the error already written to the context.
[[nodiscard]] takt::Status select_items(const CommandOptions& options, const core::Session& session,
                                        const CliContext& context, std::vector<std::size_t>& indexes) {
    takt::Status status{takt::Status::kOk};
    const SelectionKind kind{options.selection()};
    if (kind == SelectionKind::kGroups) {
        indexes = indexes_in(session.items(), options.groups, {});
    } else if (kind == SelectionKind::kItems) {
        std::string missing{};
        indexes = indexes_of_ids(session.items(), options.items, missing);
    } else {
        const Expected<core::Settings> settings{core::load_settings(session.locations().settings_file)};
        if (settings.has_value()) {
            indexes = indexes_ticked(session.items(), settings.value().checked, settings.value().unchecked);
            if (options.scheduled && !options.groups.empty()) {
                std::vector<std::size_t> narrowed{};
                for (const std::size_t index : indexes) {
                    const core::Group group{session.items()[index].group};
                    if (std::find(options.groups.begin(), options.groups.end(), group) != options.groups.end()) {
                        narrowed.push_back(index);
                    }
                }
                indexes = std::move(narrowed);
            }
        } else {
            context.error(
                fill(tr("error: the settings file {0} cannot be read, so --ticked cannot tell what is ticked"),
                     {session.locations().settings_file}));
            status = takt::Status::kSystemError;
        }
    }
    return status;
}

/// Keeps the items on the --mount file system: they are measured first, since an item's device is a measurement.
[[nodiscard]] takt::Status restrict_to_mount(const core::Session& session, const CliContext& context,
                                             const bool progress, const std::uint64_t device,
                                             std::vector<std::size_t>& indexes) {
    takt::Status status{takt::Status::kOk};
    std::vector<core::Measurement> measurements{};
    static_cast<void>(scan_indexes(session, indexes, context, progress, measurements));
    if (context.cancelled()) {
        context.error(tr("cancelled"));
        status = takt::Status::kInterrupted;
    } else {
        indexes = keep_on_device(indexes, measurements, device);
    }
    return status;
}

[[nodiscard]] takt::Status print_json(const std::string& json, const CliContext& context,
                                      const takt::CommandOutput& out) {
    takt::Status status{takt::Status::kOk};
    if (json.empty()) {
        context.error(tr("error: the result could not be written as JSON"));
        status = takt::Status::kSystemError;
    } else {
        out.line(json);
    }
    return status;
}

/// What the person at the terminal (or the options) say about going on: kOk to clean, kAborted through the context's
/// outcome, kInterrupted for Ctrl+C.
[[nodiscard]] takt::Status confirm_clean(const CommandOptions& options, const core::Plan& plan, CliContext& context,
                                         const takt::CommandOutput& out, bool& go_on) {
    takt::Status status{takt::Status::kOk};
    go_on = false;
    const CleanDecision decision{decide_clean(options.dry_run, options.yes, context.terminal.input)};
    if (decision == CleanDecision::kClean) {
        go_on = true;
    } else if (decision == CleanDecision::kAsk) {
        const std::string question{fill(tr("Clean these {0} items, about {1}?"),
                                        {std::to_string(plan_work_count(plan)), format_bytes(plan.estimated_bytes())})};
        const Answer answer{confirm(question, context, out)};
        if (answer == Answer::kYes) {
            go_on = true;
        } else if (answer == Answer::kCancelled) {
            status = takt::Status::kInterrupted;
        } else {
            out.line(tr("Nothing done."));
            context.set_outcome(ExitCode::kAborted);
        }
    } else {
        out.line(tr("nothing done: run with --yes to clean without a terminal"));
        context.set_outcome(ExitCode::kAborted);
    }
    return status;
}

/// What `plan` and `clean` work with once their options are read and the plan is made.
struct Prepared final {
    CommandOptions options;
    std::unique_ptr<core::Session> session;
    core::EngineContext engine_context;
    core::Plan plan;
};

/// Reads the options, opens the session, chooses the items and makes the plan. On an error the reason is already
/// written to the context's errors.
[[nodiscard]] takt::Status prepare(const CliContext& context, const takt::CommandArguments& arguments,
                                   const bool is_clean, Prepared& prepared) {
    CommandOptions& options{prepared.options};
    std::string error{};
    takt::Status status{
        parse_command_options(is_clean ? CommandKind::kClean : CommandKind::kPlan, arguments.tokens(), options, error)};
    if (!takt::is_ok(status)) {
        context.error(fill(is_clean ? tr("error: clean: {0}") : tr("error: plan: {0}"), {error}));
    } else {
        prepared.session = open_session_for(options, context, status);
    }
    if (!takt::is_ok(status)) {
        return status;
    }
    const core::Session& session{*prepared.session};
    report_issues(session, context);
    std::uint64_t mount_device{0U};
    status = check_names(options, session, context, mount_device);
    std::vector<std::size_t> indexes{};
    if (takt::is_ok(status)) {
        status = select_items(options, session, context, indexes);
    }
    if (takt::is_ok(status) && (mount_device != 0U)) {
        status = restrict_to_mount(session, context, !options.json, mount_device, indexes);
    }
    if (!takt::is_ok(status)) {
        return status;
    }

    core::PlanOptions plan_options{};
    plan_options.interactive =
        !options.scheduled && plan_is_interactive(options.yes, context.terminal.input || context.person_confirmed);
    plan_options.named_items = options.items;
    plan_options.dry_run = options.dry_run;
    plan_options.use_trash = options.trash;
    plan_options.no_trash = options.no_trash;
    prepared.engine_context = session.engine_context(context.cancel);
    prepared.engine_context.dry_run = options.dry_run;
    Expected<core::Plan> made{core::make_plan(session.items(), indexes, session.registries(), session.guards(),
                                              prepared.engine_context, plan_options)};
    if (made.has_value()) {
        prepared.plan = made.take();
    } else {
        context.error(tr("error: the plan could not be made"));
        status = takt::Status::kSystemError;
    }
    return status;
}

/// Takes a snapshot of the system before a clean that touches it (--snapshot). @return false when one was needed and
/// could not be taken: then nothing is cleaned.
[[nodiscard]] bool snapshot_before(const core::Session& session, const core::Plan& plan, const bool dry_run,
                                   const CliContext& context, const takt::CommandOutput& out) {
    if (!core::plan_touches_system(plan, core::system_item_ids(session.items()))) {
        out.line(tr("No snapshot needed: this clean does not touch the system."));
        return true;
    }
    const core::SnapshotSetup setup{core::find_snapshot_tool()};
    if (setup.tool == core::SnapshotTool::kNone) {
        context.error(
            tr("error: --snapshot: no snapshot tool is set up (snapper with a root configuration, or Timeshift); "
               "nothing was cleaned"));
        return false;
    }
    if (dry_run) {
        out.line(fill(tr("A snapshot would be taken first with {0}."), {setup.program}));
        return true;
    }
    out.line(fill(tr("Taking a snapshot with {0}..."), {setup.program}));
    std::string message{};
    if (!takt::is_ok(core::take_snapshot(setup, "before cleaning with Housewerk", message))) {
        context.error(fill(tr("error: the snapshot failed, so nothing was cleaned: {0}"), {message}));
        return false;
    }
    out.line(tr("Snapshot taken."));
    return true;
}

/// Asks (or not), carries the plan out, prints the summary and records it. The exit code beyond the status is set on
/// the context.
[[nodiscard]] takt::Status execute_clean(CliContext& context, const Prepared& prepared,
                                         const takt::CommandOutput& out) {
    const core::Session& session{*prepared.session};
    const core::Plan& plan{prepared.plan};
    bool go_on{false};
    takt::Status status{confirm_clean(prepared.options, plan, context, out, go_on)};
    if (!takt::is_ok(status) || !go_on) {
        return status;
    }
    if (prepared.options.snapshot && !snapshot_before(session, plan, prepared.options.dry_run, context, out)) {
        context.set_outcome(ExitCode::kPartial);
        return takt::Status::kOk;
    }
    core::Summary summary{};
    status = run_plan(session, plan, prepared.engine_context, summary);
    if (!takt::is_ok(status)) {
        context.error(
            fill(tr("error: the plan could not be carried out (it may have expired): {0}"), {takt::to_string(status)}));
        return status;
    }
    if (prepared.options.json) {
        status = print_json(render_plan_json(plan, session.items(), &summary), context, out);
    } else {
        out.write(render_summary_text(summary, session.items(), context.terminal.width));
    }
    record_history_and_log(session, plan, summary, context, prepared.options.scheduled);

    const bool attention{std::any_of(summary.items.begin(), summary.items.end(), [](const core::ItemResult& result) {
        return core::outcome_needs_attention(result.outcome);
    })};
    if (summary.cancelled) {
        status = takt::Status::kInterrupted;
    } else if (attention) {
        context.set_outcome(ExitCode::kPartial);
    } else {
        // Everything planned was done (or only looked at, in a dry run).
    }
    return status;
}

/// Asks for root (cli/elevate.hpp) when items of @p plan were left out because they need it.
void want_root_for(const core::Plan& plan, const CommandOptions& options, CliContext& context) {
    if (options.json || options.scheduled || (::geteuid() == 0U)) {
        return;
    }
    const std::size_t count{
        static_cast<std::size_t>(std::count_if(plan.items.begin(), plan.items.end(), [](const core::ItemPlan& item) {
            return std::any_of(item.skipped.begin(), item.skipped.end(), [](const core::Skipped& skipped) {
                return skipped.reason == core::SkipReason::kNeedsRoot;
            });
        }))};
    if (count > 0U) {
        context.want_root(fill(tr("{0} of the chosen items need root."), {std::to_string(count)}));
    }
}

[[nodiscard]] takt::Status run_plan_or_clean(CliContext& context, const takt::CommandArguments& arguments,
                                             const takt::CommandOutput& out, const bool is_clean) {
    Prepared prepared{};
    takt::Status status{prepare(context, arguments, is_clean, prepared)};
    if (takt::is_ok(status)) {
        want_root_for(prepared.plan, prepared.options, context);
        const core::Plan& plan{prepared.plan};
        const core::Session& session{*prepared.session};
        const bool shows_only{!is_clean || (plan_work_count(plan) == 0U)};
        if (prepared.options.json && shows_only) {
            status = print_json(render_plan_json(plan, session.items(), nullptr), context, out);
        } else if (shows_only) {
            out.write(render_plan_text(plan, session.items()));
            if (is_clean) {
                out.line(tr("Nothing to clean."));
            }
        } else {
            if (!prepared.options.json) {
                out.write(render_plan_text(plan, session.items()));
            }
            status = execute_clean(context, prepared, out);
        }
    }
    return status;
}

}  // namespace

takt::Status add_clean_commands(CliContext& context) noexcept {
    takt::Status status{context.commands.add(
        "plan", tr("Shows what a clean would do, and changes nothing"), usage_text(),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_plan_or_clean(context, arguments, out, false);
        })};
    if (takt::is_ok(status)) {
        status = context.commands.add(
            "clean", tr("Cleans the chosen items, after showing the plan"), usage_text(),
            [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
                return run_plan_or_clean(context, arguments, out, true);
            });
    }
    return status;
}

}  // namespace house::cli
