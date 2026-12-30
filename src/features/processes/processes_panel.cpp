// The Processes panel: Live (the CPU, memory and busiest processes, refreshed every second) and the process check (a
// sample of a few seconds, then the findings), each with End or signal. Sampling, asking whether a process may be
// ended and signalling it run on job threads; the panel only draws and polls.

#include <imgui.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "core/format.hpp"
#include "core/text.hpp"
#include "features/processes/processes_format.hpp"
#include "features/processes/processes_job.hpp"
#include "features/processes/processes_panel.hpp"
#include "features/processes/processes_watch.hpp"
#include "features/processes/processes_watch_job.hpp"
#include "gui/gui_context.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr int kDefaultSeconds{3};
constexpr int kMaxSeconds{60};
constexpr std::chrono::milliseconds kGrace{5000};
constexpr double kLiveSeconds{1.0};
constexpr std::size_t kLiveRows{50U};
constexpr float kGraphLines{4.0F};
constexpr float kPermilleToPercent{10.0F};
constexpr std::array<processes::WatchSort, 3U> kSorts{processes::WatchSort::kCpu, processes::WatchSort::kMemory,
                                                      processes::WatchSort::kIo};
const ImVec4 kErrorColour{1.0F, 0.45F, 0.45F, 1.0F};
const ImVec4 kNoteColour{0.65F, 0.65F, 0.65F, 1.0F};
const ImVec4 kWarningColour{1.0F, 0.8F, 0.3F, 1.0F};
const ImVec4 kSuspiciousColour{1.0F, 0.45F, 0.35F, 1.0F};

[[nodiscard]] ImVec4 severity_colour(const processes::Severity severity) noexcept {
    switch (severity) {
        case processes::Severity::kSuspicious:
            return kSuspiciousColour;
        case processes::Severity::kWarning:
            return kWarningColour;
        case processes::Severity::kNote:
            break;
    }
    return kNoteColour;
}

void note(const std::string& line) {
    ImGui::PushStyleColor(ImGuiCol_Text, kNoteColour);
    ImGui::TextWrapped("%s", line.c_str());
    ImGui::PopStyleColor();
}

/// Rates as ImGui plots them, each divided by @p scale.
[[nodiscard]] std::vector<float> as_floats(const std::vector<std::uint64_t>& values, const float scale) {
    std::vector<float> points{};
    points.reserve(values.size());
    for (const std::uint64_t value : values) {
        points.push_back(static_cast<float>(value) / scale);
    }
    return points;
}

class ProcessesPanel final : public Panel {
public:
    ProcessesPanel()
        : job_{platform::SystemRoots{}, processes::EndContext{::getpid(), ::getuid(), ::geteuid() == 0U}} {}

    [[nodiscard]] std::string_view title() const noexcept override {
        return "Processes";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Processes");
    }

    void draw() noexcept override {
        const bool busy{job_.busy()};
        const processes::JobView view{job_.view()};
        if (ImGui::BeginTabBar("processes")) {
            if (ImGui::BeginTabItem(tr("Live").data())) {
                draw_live(busy);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(tr("Check").data())) {
                draw_check(view, busy);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        draw_end_popup(view, busy);
        if ((view.ends > 0U) && (view.ends == shown_ends_)) {
            draw_end_result(view.ended);
        }
    }

private:
    /// The Live tab: the machine's CPU and memory over the last two minutes and the busiest processes, refreshed every
    /// second while the tab is shown; a selected process can be ended or sent a signal.
    void draw_live(const bool busy) {
        const double now{ImGui::GetTime()};
        live_sort_ = std::clamp(live_sort_, 0, static_cast<int>(kSorts.size()) - 1);
        if (!live_paused_ && ((now - live_refreshed_) >= kLiveSeconds)) {
            if (live_job_.refresh(kSorts[static_cast<std::size_t>(live_sort_)], kLiveRows)) {
                live_refreshed_ = now;
            }
        }
        static_cast<void>(ImGui::Checkbox(tr("Pause").data(), &live_paused_));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0F);
        static_cast<void>(ImGui::Combo(tr("Busiest by").data(), &live_sort_, "CPU\0Memory\0Disk\0"));
        live_sort_ = std::clamp(live_sort_, 0, static_cast<int>(kSorts.size()) - 1);
        const processes::WatchView view{live_job_.view()};
        if (view.refreshes == 0U) {
            ImGui::TextUnformatted(tr("Measuring...").data());
            return;
        }
        draw_live_graphs(view);
        draw_live_table(view.sample);
        draw_live_selected(view.sample, busy);
    }

    static void draw_live_graphs(const processes::WatchView& view) {
        const processes::WatchSample& sample{view.sample};
        const float height{ImGui::GetTextLineHeight() * kGraphLines};
        const float width{(ImGui::GetContentRegionAvail().x * 0.5F) - ImGui::GetStyle().ItemSpacing.x};
        const std::vector<float> cpu{as_floats(view.history.cpu_permille(), kPermilleToPercent)};
        const std::vector<float> memory{as_floats(view.history.memory_used(), 1.0F)};
        const std::string cpu_label{fill(tr("CPU {0} of {1} cores"), {processes::core_percent_text(sample.cpu_share),
                                                                      std::to_string(sample.cores)})};
        const std::string memory_label{fill(tr("Memory {0} of {1}"), {core::format_bytes(sample.memory_used),
                                                                      core::format_bytes(sample.memory_total)})};
        ImGui::PlotLines("##cpu", cpu.data(), static_cast<int>(cpu.size()), 0, cpu_label.c_str(), 0.0F, 100.0F,
                         ImVec2{width, height});
        ImGui::SameLine();
        ImGui::PlotLines("##memory", memory.data(), static_cast<int>(memory.size()), 0, memory_label.c_str(), 0.0F,
                         static_cast<float>(sample.memory_total), ImVec2{width, height});
        note(fill(tr("{0} processes: {1} running, {2} stuck (D), {3} zombies. Load {4}."),
                  {std::to_string(sample.processes), std::to_string(sample.running), std::to_string(sample.stuck),
                   std::to_string(sample.zombies), processes::load_text(sample.load)}));
    }

    void draw_live_table(const processes::WatchSample& sample) {
        constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                         ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY};
        if (!ImGui::BeginTable("live", 8, kFlags, ImVec2{0.0F, -ImGui::GetFrameHeightWithSpacing() * 2.0F})) {
            return;
        }
        for (const std::string_view title :
             {tr("PID"), tr("Program"), tr("User"), tr("State"), tr("CPU"), tr("Memory"), tr("Read"), tr("Write")}) {
            ImGui::TableSetupColumn(title.data());
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        for (const processes::WatchRow& row : sample.rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string label{std::to_string(row.pid)};
            if (ImGui::Selectable(label.c_str(), row.pid == live_selected_, ImGuiSelectableFlags_SpanAllColumns)) {
                live_selected_ = row.pid;
            }
            for (const std::string& text :
                 {row.name, row.user, processes::state_text(row.state), processes::core_percent_text(row.cpu_core),
                  core::format_bytes(row.rss),
                  row.has_io ? (core::format_bytes(row.read_per_second) + "/s") : std::string{"-"},
                  row.has_io ? (core::format_bytes(row.write_per_second) + "/s") : std::string{"-"}}) {
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(text.c_str());
            }
        }
        ImGui::EndTable();
    }

    /// "End or signal..." for the selected process, through the same dialog as the check's findings.
    void draw_live_selected(const processes::WatchSample& sample, const bool busy) {
        const auto found{std::find_if(sample.rows.begin(), sample.rows.end(),
                                      [this](const processes::WatchRow& row) { return row.pid == live_selected_; })};
        ImGui::BeginDisabled(busy || (found == sample.rows.end()));
        if (ImGui::Button(tr("End or signal...").data()) && (found != sample.rows.end())) {
            asked_for_ = found->pid;
            asked_ticks_ = found->start_ticks;
            asked_name_ = found->name;
            asks_before_ = job_.view().asks;
            if (job_.ask(asked_for_)) {
                open_popup_ = true;
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        note(std::string{tr("Select a process to end it or send it a signal.")});
    }

    void draw_check(const processes::JobView& view, const bool busy) {
        draw_controls(view, busy);
        if (view.running == processes::JobKind::kChecking) {
            const float share{(view.seconds == 0U) ? 0.0F
                                                   : static_cast<float>(std::min(1.0, view.elapsed / view.seconds))};
            ImGui::ProgressBar(share, ImVec2{-1.0F, 0.0F}, tr("Sampling the processes...").data());
        }
        if (view.running == processes::JobKind::kEnding) {
            ImGui::TextUnformatted(tr("Ending the process (SIGTERM, then SIGKILL after 5 s)...").data());
        }
        if (view.checks == 0U) {
            note(
                std::string{tr("The check samples every process for a few seconds, then looks for heavy use, stuck or "
                               "leftover programs and programs that hide. It changes nothing. A finding is worth "
                               "a look, not proof.")});
        } else {
            draw_findings(view, busy);
        }
    }

    void draw_controls(const processes::JobView& view, const bool busy) {
        ImGui::BeginDisabled(busy);
        if (ImGui::Button(tr("Check").data())) {
            seconds_ = std::clamp(seconds_, 1, kMaxSeconds);
            selected_ = -1;
            static_cast<void>(job_.check(static_cast<std::uint32_t>(seconds_)));
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100.0F);
        static_cast<void>(ImGui::InputInt(tr("seconds").data(), &seconds_));
        ImGui::EndDisabled();
        seconds_ = std::clamp(seconds_, 1, kMaxSeconds);
        if (view.running == processes::JobKind::kChecking) {
            ImGui::SameLine();
            if (ImGui::Button(tr("Stop early").data())) {
                job_.cancel();
            }
        }
    }

    void draw_findings(const processes::JobView& view, const bool busy) {
        if (view.cancelled) {
            note(std::string{tr("Stopped early: these findings come from a shorter sample.")});
        }
        if (view.findings.empty()) {
            ImGui::TextUnformatted(tr("Nothing stands out.").data());
        }
        const float height{ImGui::GetContentRegionAvail().y * 0.5F};
        constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                         ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY};
        if (!view.findings.empty() && ImGui::BeginTable("findings", 4, kFlags, ImVec2{0.0F, height})) {
            ImGui::TableSetupColumn(tr("Severity").data());
            ImGui::TableSetupColumn(tr("Name").data());
            ImGui::TableSetupColumn(tr("PID").data());
            ImGui::TableSetupColumn(tr("Finding").data(), ImGuiTableColumnFlags_WidthStretch, 3.0F);
            ImGui::TableHeadersRow();
            for (std::size_t index{0U}; index < view.findings.size(); ++index) {
                draw_row(view.findings[index], static_cast<int>(index));
            }
            ImGui::EndTable();
        }
        const bool valid{(selected_ >= 0) && (static_cast<std::size_t>(selected_) < view.findings.size())};
        if (valid) {
            draw_selected(view, static_cast<std::size_t>(selected_), busy);
        }
        for (const std::string& line : processes::check_notes(view.summary)) {
            note(line);
        }
    }

    void draw_row(const processes::Finding& finding, const int index) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID(index);
        const bool selected{selected_ == index};
        ImGui::PushStyleColor(ImGuiCol_Text, severity_colour(finding.severity));
        const std::string severity{processes::severity_name(finding.severity)};
        if (ImGui::Selectable(severity.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns)) {
            selected_ = index;
        }
        ImGui::PopStyleColor();
        ImGui::PopID();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(finding.name.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(processes::pids_text(finding.pids).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(finding.title.c_str());
    }

    void draw_selected(const processes::JobView& view, const std::size_t index, const bool busy) {
        const processes::Finding& finding{view.findings[index]};
        ImGui::Separator();
        ImGui::TextWrapped("%s", finding.detail.c_str());
        const bool can_end{!finding.pids.empty() && (index < view.start_ticks.size())};
        ImGui::BeginDisabled(busy || !can_end);
        if (ImGui::Button(tr("End or signal...").data())) {
            asked_for_ = finding.pids.front();
            asked_ticks_ = view.start_ticks[index];
            asked_name_ = finding.name;
            asks_before_ = view.asks;
            if (job_.ask(asked_for_)) {
                open_popup_ = true;
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        note(fill(tr("Ends the finding's main process ({0}), or sends it a signal you choose."),
                  {processes::pids_text({finding.pids.front()})}));
    }

    void draw_end_popup(const processes::JobView& view, const bool busy) {
        const std::string popup{with_id(tr("End process?"), "end_popup")};
        if (open_popup_) {
            ImGui::OpenPopup(popup.c_str());
            open_popup_ = false;
        }
        if (!ImGui::BeginPopupModal(popup.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        const std::string who{fill(tr("{0} (pid {1})"), {asked_name_, std::to_string(asked_for_)})};
        const bool answered{(view.asks > asks_before_) && (view.asked_pid == asked_for_)};
        bool close{false};
        if (!answered) {
            ImGui::TextUnformatted(tr("Checking...").data());
        } else if (view.asked_gone) {
            ImGui::TextWrapped(
                "%s", fill(tr("{0} has already ended. Check again to see the current processes."), {who}).c_str());
        } else if (!view.refusal.empty()) {
            ImGui::TextWrapped("%s", fill(tr("{0} cannot be ended from here:"), {who}).c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, kErrorColour);
            ImGui::TextWrapped("%s", view.refusal.c_str());
            ImGui::PopStyleColor();
        } else {
            close = draw_signal_choice(who, view);
            ImGui::SameLine();
        }
        ImGui::BeginDisabled(busy && !answered);
        if (ImGui::Button(tr("Close").data())) {
            close = true;
        }
        ImGui::EndDisabled();
        if (close) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /// What to send: End process (SIGTERM, then SIGKILL), or one signal of the list. @return true when sent.
    [[nodiscard]] bool draw_signal_choice(const std::string& who, const processes::JobView& view) {
        const std::vector<processes::SignalInfo> infos{processes::signal_infos()};
        std::vector<std::string> labels{std::string{tr("End process: SIGTERM, then SIGKILL after 5 s")}};
        for (const processes::SignalInfo& info : infos) {
            labels.emplace_back(info.title);
        }
        signal_choice_ = std::min(signal_choice_, labels.size() - 1U);
        ImGui::TextWrapped("%s", fill(tr("What to send to {0}?"), {who}).c_str());
        if (ImGui::BeginCombo("##signal", labels[signal_choice_].c_str())) {
            for (std::size_t index{0U}; index < labels.size(); ++index) {
                if (ImGui::Selectable(labels[index].c_str(), index == signal_choice_)) {
                    signal_choice_ = index;
                }
            }
            ImGui::EndCombo();
        }
        const bool end{signal_choice_ == 0U};
        const std::string explained{
            end ? std::string{tr("It is sent SIGTERM, which asks it to finish; if it is still running after 5 s it is "
                                 "sent SIGKILL, which ends it at once and loses what it did not save.")}
                : fill(tr("It {0}."), {infos[signal_choice_ - 1U].what})};
        ImGui::TextWrapped("%s", explained.c_str());
        const std::string button{end ? std::string{tr("End process")}
                                     : fill(tr("Send {0}"), {std::string{infos[signal_choice_ - 1U].title}})};
        if (!ImGui::Button(button.c_str())) {
            return false;
        }
        const bool started{end ? job_.end(asked_for_, asked_ticks_, kGrace)
                               : job_.send(asked_for_, asked_ticks_, infos[signal_choice_ - 1U].signal, kGrace)};
        if (started) {
            shown_ends_ = view.ends + 1U;
        }
        return started;
    }

    static void draw_end_result(const processes::EndResult& result) {
        if (result.done()) {
            ImGui::TextWrapped("%s", result.message.c_str());
            note(std::string{tr("Check again to see the processes now.")});
        } else {
            ImGui::PushStyleColor(ImGuiCol_Text, kErrorColour);
            ImGui::TextWrapped("%s", fill(tr("Not done: {0}"), {result.message}).c_str());
            ImGui::PopStyleColor();
        }
    }

    processes::ProcessesJob job_;
    processes::ProcessesWatchJob live_job_{platform::SystemRoots{}};
    double live_refreshed_{-kLiveSeconds};
    bool live_paused_{false};
    int live_sort_{0};
    std::int32_t live_selected_{0};
    int seconds_{kDefaultSeconds};
    int selected_{-1};
    bool open_popup_{false};
    std::int32_t asked_for_{0};
    std::uint64_t asked_ticks_{0U};
    std::string asked_name_;
    std::uint64_t asks_before_{0U};
    std::uint64_t shown_ends_{0U};   ///< the number of the End process whose result is shown (0: none)
    std::size_t signal_choice_{0U};  ///< 0: End process; otherwise the signal_infos() entry before it
};

}  // namespace

takt::Status register_processes_panels(GuiContext& context) noexcept {
    context.panels.push_back(std::make_unique<ProcessesPanel>());
    return takt::Status::kOk;
}

}  // namespace house::gui
