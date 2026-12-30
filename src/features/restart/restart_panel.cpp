// The Restarts panel: what needs a restart or a reboot after upgrades, with the command for each, which the person
// copies and runs. The check runs on a RestartJob thread; the panel only draws and polls. The window never runs as
// root, so it sees only the window user's processes and says how to see every service.

#include <imgui.h>
#include <unistd.h>

#include <memory>
#include <string>

#include "core/text.hpp"
#include "features/restart/restart.hpp"
#include "features/restart/restart_format.hpp"
#include "features/restart/restart_job.hpp"
#include "features/restart/restart_panel.hpp"
#include "gui/gui_context.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

const ImVec4 kWarningColour{1.0F, 0.8F, 0.35F, 1.0F};
const ImVec4 kNoteColour{0.65F, 0.65F, 0.65F, 1.0F};

void note(const std::string& line) {
    ImGui::PushStyleColor(ImGuiCol_Text, kNoteColour);
    ImGui::TextWrapped("%s", line.c_str());
    ImGui::PopStyleColor();
}

void draw_row(const restart::Restart& restart, const std::size_t index) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    const std::string title{restart::title_text(restart)};
    ImGui::TextUnformatted(title.c_str());
    if (ImGui::IsItemHovered()) {
        const std::string files{restart::files_text(restart)};
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40.0F);
        ImGui::TextUnformatted(files.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    ImGui::TableNextColumn();
    const std::string advice{restart::advice_text(restart)};
    if (restart.caution) {
        ImGui::PushStyleColor(ImGuiCol_Text, kWarningColour);
    }
    ImGui::TextWrapped("%s", advice.c_str());
    if (restart.caution) {
        ImGui::PopStyleColor();
    }
    if (!restart.command.empty()) {
        ImGui::PushID(static_cast<int>(index));
        if (ImGui::SmallButton(tr("Copy command").data())) {
            ImGui::SetClipboardText(restart.command.c_str());
        }
        ImGui::PopID();
    }
    ImGui::TableNextColumn();
    const std::string processes{restart::processes_text(restart)};
    ImGui::TextWrapped("%s", processes.c_str());
}

class RestartPanel final : public Panel {
public:
    RestartPanel() : job_{platform::SystemRoots{}, ::geteuid() == 0U, ::getpid()} {}

    [[nodiscard]] std::string_view title() const noexcept override {
        return "Restarts";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Restarts");
    }

    void draw() noexcept override {
        if (!started_) {
            started_ = job_.start();
        }
        const bool busy{job_.busy()};
        ImGui::BeginDisabled(busy);
        if (ImGui::Button(tr("Check again").data())) {
            static_cast<void>(job_.start());
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        note(busy ? std::string{tr("Checking...")}
                  : std::string{tr("Programs still running code that an upgrade removed or replaced. Housewerk only "
                                   "looks: copy a command and run it yourself.")});
        const restart::JobView view{job_.view()};
        if (view.checks == 0U) {
            return;
        }
        const restart::Report& report{view.report};
        ImGui::Separator();
        const std::string reboot{restart::reboot_text(report.reboot)};
        if (report.reboot.needed()) {
            ImGui::PushStyleColor(ImGuiCol_Text, kWarningColour);
        }
        ImGui::TextWrapped("%s", reboot.c_str());
        if (report.reboot.needed()) {
            ImGui::PopStyleColor();
        }
        if (!report.root) {
            note(fill(tr("The window sees only your own processes. To see every service, run {0} in a terminal."),
                      {"sudo housewerk check-restart"}));
        }
        ImGui::Separator();
        if (report.restarts.empty()) {
            const std::string nothing{restart::nothing_text(report)};
            ImGui::TextWrapped("%s", nothing.c_str());
            return;
        }
        constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                         ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY};
        if (ImGui::BeginTable("restarts", 3, kFlags)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn(tr("What").data(), ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableSetupColumn(tr("What to do").data(), ImGuiTableColumnFlags_WidthStretch, 2.0F);
            ImGui::TableSetupColumn(tr("Processes").data(), ImGuiTableColumnFlags_WidthStretch, 1.5F);
            ImGui::TableHeadersRow();
            for (std::size_t index{0U}; index < report.restarts.size(); ++index) {
                draw_row(report.restarts[index], index);
            }
            ImGui::EndTable();
        }
    }

private:
    restart::RestartJob job_;
    bool started_{false};
};

}  // namespace

takt::Status register_restart_panels(GuiContext& context) noexcept {
    context.panels.push_back(std::make_unique<RestartPanel>());
    return takt::Status::kOk;
}

}  // namespace house::gui
