#include "gui/plan_panel.hpp"

#include <imgui.h>

#include <string>
#include <utility>

#include "core/text.hpp"
#include "gui/clean_view.hpp"
#include "gui/label.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr ImVec4 kRed{1.0F, 0.45F, 0.45F, 1.0F};
constexpr ImVec4 kAmber{1.0F, 0.75F, 0.3F, 1.0F};
constexpr ImVec4 kGreen{0.45F, 0.85F, 0.5F, 1.0F};

void text(const std::string& line) {
    ImGui::TextUnformatted(line.c_str());
}

void wrapped(const std::string& line) {
    ImGui::TextWrapped("%s", line.c_str());
}

[[nodiscard]] ImVec4 tone_colour(const Tone tone) noexcept {
    switch (tone) {
        case Tone::kBad:
            return kRed;
        case Tone::kWarn:
            return kAmber;
        case Tone::kGood:
            return kGreen;
        case Tone::kNeutral:
            break;
    }
    return ImGui::GetStyle().Colors[ImGuiCol_TextDisabled];
}

/// Sizes the next modal as a share of the window it opens in.
void size_modal(const float width_share, const float height_share) {
    const ImVec2 size{ImGui::GetMainViewport()->Size};
    ImGui::SetNextWindowSize(ImVec2{size.x * width_share, size.y * height_share}, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5F, 0.5F});
}

/// One item of the plan, inside its tree node.
void draw_item_plan(const core::ItemPlan& item) {
    for (const core::PlannedRoot& root : item.roots) {
        text(plan_root_line(root));
    }
    for (const core::PlannedCommand& command : item.commands) {
        text(plan_command_line(command));
    }
    for (const core::PlannedEdit& edit : item.edits) {
        text(plan_edit_line(edit));
    }
    for (const core::Skipped& skipped : item.skipped) {
        ImGui::TextColored(kAmber, "%s", fill(tr("skipped {0}"), {plan_skipped_line(skipped)}).c_str());
    }
    if (item.min_age_seconds > 0U) {
        ImGui::TextDisabled(
            "%s", fill(tr("only files older than {0} days"), {std::to_string(item.min_age_seconds / 86400U)}).c_str());
    }
}

}  // namespace

void CleanFlow::request_plan(std::vector<std::string> ids) {
    if (ids.empty()) {
        return;
    }
    ids_ = std::move(ids);
    state_->last_error.clear();
    replan();
}

void CleanFlow::replan() {
    PlanRequest request{};
    request.item_ids = ids_;
    request.trash = trash_;
    request.dry_run = dry_run_;
    state_->planning = backend_->plan(std::move(request));
}

bool CleanFlow::draw() {
    draw_plan();
    draw_progress();
    return draw_summary();
}

void CleanFlow::draw_plan() {
    const std::string popup{with_id(tr("Plan"), "plan_popup")};
    if (state_->has_plan && (state_->cleaning == 0U) && !ImGui::IsPopupOpen(popup.c_str())) {
        ImGui::OpenPopup(popup.c_str());
        dry_run_ = state_->plan.dry_run;  // the box says what the plan shown is
    }
    size_modal(0.7F, 0.75F);
    if (!ImGui::BeginPopupModal(popup.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        return;
    }
    const core::Plan& plan{state_->plan};
    const bool planning{state_->planning != 0U};
    wrapped(std::string{plan.dry_run ? tr("Dry run: this is what the clean would do. Nothing will be changed.")
                                     : tr("This is exactly what the clean will do. Nothing has changed yet.")});
    if (!state_->last_error.empty()) {
        ImGui::TextColored(kRed, "%s", state_->last_error.c_str());
    }
    ImGui::Separator();

    draw_plan_options(planning);
    draw_plan_items(plan, planning);
    draw_plan_buttons(plan, planning);
    ImGui::EndPopup();
}

void CleanFlow::draw_plan_options(const bool planning) {
    // The options come first: changing one of the first two makes a new plan, because the plan names what it does.
    bool changed{false};
    ImGui::BeginDisabled(planning);
    changed = ImGui::Checkbox(tr("Move to the trash instead of deleting").data(), &trash_) || changed;
    changed = ImGui::Checkbox(tr("Dry run (changes nothing)").data(), &dry_run_) || changed;
    if (!state_->info.snapshot_tool.empty()) {
        ImGui::BeginDisabled(dry_run_);
        const std::string label{fill(tr("Take a snapshot first ({0})"), {state_->info.snapshot_tool})};
        static_cast<void>(ImGui::Checkbox(label.c_str(), &snapshot_));
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("%s", tr("only when the clean touches the system").data());
    }
    ImGui::EndDisabled();
    if (changed) {
        replan();
    }
    ImGui::Separator();
}

void CleanFlow::draw_plan_items(const core::Plan& plan, const bool planning) {
    const float footer{(ImGui::GetFrameHeightWithSpacing() * 2.0F) + ImGui::GetTextLineHeightWithSpacing()};
    if (ImGui::BeginChild("plan_items", ImVec2{0.0F, -footer}, ImGuiChildFlags_Borders)) {
        if (planning) {
            ImGui::TextDisabled("%s", tr("Planning again...").data());
        }
        const bool open_all{plan.items.size() <= 3U};
        for (const core::ItemPlan& item : plan.items) {
            const std::string label{item_title(state_->rows, item.item_id) + "   " + plan_item_estimate(item) + "###" +
                                    item.item_id};
            ImGui::SetNextItemOpen(open_all, ImGuiCond_Appearing);
            if (ImGui::TreeNode(label.c_str())) {
                draw_item_plan(item);
                ImGui::TreePop();
            }
        }
    }
    ImGui::EndChild();
}

void CleanFlow::draw_plan_buttons(const core::Plan& plan, const bool planning) {
    text(plan_total_line(plan));
    const bool nothing{plan_work_count(plan) == 0U};
    ImGui::BeginDisabled(nothing || planning);
    if (ImGui::Button(plan.dry_run ? tr("Clean (dry run)").data() : tr("Clean").data())) {
        state_->begin_clean(backend_->clean(plan.id, snapshot_ && !plan.dry_run));
        cancel_requested_ = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel").data())) {
        state_->has_plan = false;
        state_->planning = 0U;  // a plan still on its way is not shown when it comes
        ImGui::CloseCurrentPopup();
    }
    if (nothing && !planning) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", tr("There is nothing to do.").data());
    }
}

void CleanFlow::draw_progress() {
    const std::string popup{with_id(tr("Cleaning"), "cleaning_popup")};
    if (state_->cleaning != 0U && !ImGui::IsPopupOpen(popup.c_str())) {
        ImGui::OpenPopup(popup.c_str());
    }
    size_modal(0.5F, 0.0F);
    if (!ImGui::BeginPopupModal(popup.c_str(), nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        return;
    }
    if (state_->cleaning == 0U) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const ProgressView view{progress_of(*state_)};
    text(view.headline);
    if (!view.where.empty()) {
        ImGui::TextDisabled("%s", view.where.c_str());
    }
    ImGui::ProgressBar(view.fraction, ImVec2{-1.0F, 0.0F}, view.counts.c_str());
    text(view.removed);
    ImGui::Separator();
    ImGui::BeginDisabled(!view.can_cancel || cancel_requested_);
    if (ImGui::Button(tr("Cancel").data())) {
        backend_->cancel(state_->cleaning);
        cancel_requested_ = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (cancel_requested_) {
        ImGui::TextDisabled("%s", tr("Cancelling: the step that is running finishes first.").data());
    } else {
        ImGui::TextDisabled("%s", view.cancel_note.c_str());
    }
    ImGui::EndPopup();
}

bool CleanFlow::draw_summary() {
    const std::string popup{with_id(tr("Summary"), "summary_popup")};
    if (state_->has_summary && (state_->cleaning == 0U) && !ImGui::IsPopupOpen(popup.c_str())) {
        ImGui::OpenPopup(popup.c_str());
    }
    size_modal(0.7F, 0.7F);
    if (!ImGui::BeginPopupModal(popup.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        return false;
    }
    const core::Summary& summary{state_->summary};
    const float footer{(ImGui::GetTextLineHeightWithSpacing() * 6.0F) + ImGui::GetFrameHeightWithSpacing()};
    if (ImGui::BeginChild("summary_items", ImVec2{0.0F, -footer}, ImGuiChildFlags_Borders)) {
        if (ImGui::BeginTable("summary", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn(tr("Item").data());
            ImGui::TableSetupColumn(tr("Result").data());
            ImGui::TableSetupColumn(summary.dry_run ? tr("Would remove").data() : tr("Removed").data());
            ImGui::TableSetupColumn(tr("Message").data());
            ImGui::TableHeadersRow();
            for (const SummaryRow& row : summary_rows(summary, state_->rows)) {
                ImGui::TableNextRow();
                static_cast<void>(ImGui::TableNextColumn());
                text(row.title);
                static_cast<void>(ImGui::TableNextColumn());
                ImGui::TextColored(tone_colour(row.tone), "%s", row.outcome.c_str());
                static_cast<void>(ImGui::TableNextColumn());
                text(row.removed);
                static_cast<void>(ImGui::TableNextColumn());
                ImGui::TextWrapped("%s", row.message.c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
    text(summary_freed_line(summary));
    for (const std::string& note :
         summary_notes(summary, state_->rows, plan_uses_trash(state_->plan), state_->snapshot_taken)) {
        ImGui::TextDisabled("%s", note.c_str());
    }
    bool closed{false};
    if (ImGui::Button(tr("Close").data())) {
        state_->has_summary = false;
        closed = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return closed;
}

}  // namespace house::gui
