// The Schedule panel: the scheduled clean of the ticked items, shown, set and removed. Its actions run on a
// ScheduleJob thread; the panel only draws and polls.

#include <imgui.h>

#include <array>
#include <memory>
#include <string>

#include "core/text.hpp"
#include "features/schedule/schedule.hpp"
#include "features/schedule/schedule_job.hpp"
#include "features/schedule/schedule_panel.hpp"
#include "gui/gui_context.hpp"
#include "platform/spawn.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

/// `housewerk` next to this program: the timer runs the command line, not the window.
[[nodiscard]] std::string house_program() {
    const Expected<std::string> self{platform::self_executable()};
    if (!self.has_value()) {
        return std::string{};
    }
    const std::string& path{self.value()};
    return path.substr(0U, path.rfind('/') + 1U) + "housewerk";
}

class SchedulePanel final : public Panel {
public:
    SchedulePanel() : job_{[]() { return schedule::detect_setup(); }, house_program()} {}

    [[nodiscard]] std::string_view title() const noexcept override {
        return "Schedule";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Schedule");
    }

    void draw() noexcept override {
        if (!asked_) {
            asked_ = job_.refresh();
        }
        const bool busy{job_.busy()};
        const schedule::JobOutcome outcome{job_.outcome()};
        draw_state(outcome, busy);
        ImGui::Separator();
        draw_form(busy, outcome.state.installed);
        if (outcome.done && !outcome.message.empty()) {
            ImGui::Separator();
            if (outcome.ok) {
                ImGui::TextWrapped("%s", outcome.message.c_str());
            } else {
                ImGui::TextColored(ImVec4{1.0F, 0.45F, 0.45F, 1.0F}, "%s", outcome.message.c_str());
            }
        }
    }

private:
    static void draw_state(const schedule::JobOutcome& outcome, const bool busy) {
        if (!outcome.done) {
            ImGui::TextDisabled("%s", tr("Looking for a scheduled clean...").data());
            return;
        }
        if (outcome.state.installed) {
            const std::string line{
                fill(tr("Scheduled: {0}, by {1}."), {schedule::describe(outcome.state.spec), outcome.where})};
            ImGui::TextWrapped("%s", line.c_str());
            if (!outcome.state.detail.empty()) {
                ImGui::TextDisabled("%s", outcome.state.detail.c_str());
            }
        } else {
            ImGui::TextUnformatted(tr("No scheduled clean.").data());
        }
        if (busy) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", tr("(working...)").data());
        }
    }

    void draw_form(const bool busy, const bool installed) {
        ImGui::TextWrapped("%s",
                           tr("A scheduled clean removes the ticked items of the chosen groups, only on AC power, "
                              "at idle priority, for at most two hours. Nobody is asked: the policy's "
                              "unattended rules apply, and the history records each run.")
                               .data());
        ImGui::BeginDisabled(busy);
        static_cast<void>(ImGui::RadioButton(tr("Every day").data(), &weekly_, 0));
        ImGui::SameLine();
        static_cast<void>(ImGui::RadioButton(tr("Every Sunday").data(), &weekly_, 1));
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.0F);
        static_cast<void>(ImGui::InputText(tr("Time (HH:MM)").data(), time_.data(), time_.size()));
        static_cast<void>(ImGui::Checkbox(tr("Developer caches too").data(), &developer_));
        schedule::ScheduleSpec spec{};
        spec.frequency = (weekly_ == 1) ? schedule::Frequency::kWeekly : schedule::Frequency::kDaily;
        spec.developer = developer_;
        const bool valid_time{schedule::parse_time(time_.data(), spec.hour, spec.minute)};
        ImGui::BeginDisabled(!valid_time);
        if (ImGui::Button(installed ? tr("Change the schedule").data() : tr("Schedule").data())) {
            static_cast<void>(job_.set(spec));
        }
        ImGui::EndDisabled();
        if (!valid_time) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", tr("the time is HH:MM, from 00:00 to 23:59").data());
        }
        if (installed) {
            ImGui::SameLine();
            if (ImGui::Button(tr("Remove the schedule").data())) {
                static_cast<void>(job_.remove());
            }
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("%s", tr("A user timer runs while you are logged in (`loginctl enable-linger` lets it run "
                                     "without a session).")
                                      .data());
    }

    schedule::ScheduleJob job_;
    bool asked_{false};
    int weekly_{0};
    bool developer_{false};
    std::array<char, 8U> time_{'0', '3', ':', '3', '0', '\0'};
};

}  // namespace

takt::Status register_schedule_panels(GuiContext& context) noexcept {
    context.panels.push_back(std::make_unique<SchedulePanel>());
    return takt::Status::kOk;
}

}  // namespace house::gui
