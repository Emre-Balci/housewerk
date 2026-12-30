// The Memory panel: how memory is used, refreshed every two seconds, and freeing it up. Reading and freeing run on
// a MemoryJob thread; the panel only draws and polls. The window never runs as root, so the cache drops and
// compaction are shown with the command that does them.

#include <imgui.h>
#include <unistd.h>

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "core/format.hpp"
#include "core/text.hpp"
#include "features/memory/memory.hpp"
#include "features/memory/memory_format.hpp"
#include "features/memory/memory_job.hpp"
#include "features/memory/memory_panel.hpp"
#include "gui/gui_context.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr double kRefreshSeconds{2.0};
constexpr std::size_t kTop{15U};
const ImVec4 kErrorColour{1.0F, 0.45F, 0.45F, 1.0F};
const ImVec4 kNoteColour{0.65F, 0.65F, 0.65F, 1.0F};

[[nodiscard]] float share(const std::uint64_t part, const std::uint64_t whole) noexcept {
    return (whole == 0U) ? 0.0F : static_cast<float>(static_cast<double>(part) / static_cast<double>(whole));
}

void text(const std::string& line) {
    ImGui::TextWrapped("%s", line.c_str());
}

void note(const std::string& line) {
    ImGui::PushStyleColor(ImGuiCol_Text, kNoteColour);
    ImGui::TextWrapped("%s", line.c_str());
    ImGui::PopStyleColor();
}

void draw_overview(const memory::MemoryStatus& status) {
    if (!status.has_info) {
        ImGui::TextColored(kErrorColour, "%s", tr("/proc/meminfo could not be read.").data());
        return;
    }
    const platform::MemInfo& info{status.info};
    const std::string used{memory::summary_line(info)};
    ImGui::ProgressBar(share(memory::used_bytes(info), info.total), ImVec2{-1.0F, 0.0F}, used.c_str());
    note(fill(tr("Cache {0}: files kept in memory, given back as soon as programs need it."),
              {core::format_bytes(info.cached + info.buffers)}));
    if (info.swap_total > 0U) {
        const std::uint64_t swap_used{info.swap_total - std::min(info.swap_free, info.swap_total)};
        text(
            fill(tr("Swap: {0} in use of {1}."), {core::format_bytes(swap_used), core::format_bytes(info.swap_total)}));
    } else {
        text(std::string{tr("Swap: none.")});
    }
    if (status.has_pressure) {
        text(fill(tr("Pressure: {0} (tasks waited for memory {1})."),
                  {memory::pressure_word(status.pressure), memory::pressure_share(status.pressure)}));
    } else {
        note(std::string{tr("Pressure: not measured by this kernel.")});
    }
    for (const platform::ZramDevice& device : status.zram) {
        text(fill(tr("{0}: {1}."), {device.name, memory::zram_line(device)}));
    }
    if (status.zswap.present) {
        text(fill(status.zswap.enabled ? tr("zswap: on.") : tr("zswap: off."), {}));
    }
}

void draw_processes(const memory::MemoryStatus& status) {
    if (status.top.empty()) {
        return;
    }
    ImGui::TextUnformatted(tr("Biggest processes").data());
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                     ImGuiTableFlags_SizingStretchProp};
    if (ImGui::BeginTable("processes", 5, kFlags)) {
        ImGui::TableSetupColumn(tr("PID").data());
        ImGui::TableSetupColumn(tr("Name").data());
        ImGui::TableSetupColumn(tr("Resident").data());
        ImGui::TableSetupColumn(tr("Swap").data());
        ImGui::TableSetupColumn(tr("PSS").data());
        ImGui::TableHeadersRow();
        for (const memory::ProcessMemory& process : status.top) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d", static_cast<int>(process.pid));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(process.name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(core::format_bytes(process.rss).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(core::format_bytes(process.swap).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(process.has_pss ? core::format_bytes(process.pss).c_str() : "-");
        }
        ImGui::EndTable();
    }
}

class MemoryPanel final : public Panel {
public:
    MemoryPanel() : job_{platform::SystemRoots{}, ::getuid(), ::geteuid() == 0U, memory::FreeHooks{}} {}

    [[nodiscard]] std::string_view title() const noexcept override {
        return "Memory";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Memory");
    }

    void draw() noexcept override {
        const double now{ImGui::GetTime()};
        if ((now - last_refresh_) >= kRefreshSeconds) {
            if (job_.refresh(kTop)) {
                last_refresh_ = now;
            }
        }
        const bool busy{job_.busy()};
        const memory::JobView view{job_.view()};
        if (view.refreshes == 0U) {
            ImGui::TextUnformatted(tr("Reading...").data());
            return;
        }
        take_defaults(view.context);
        draw_overview(view.status);
        ImGui::Separator();
        draw_free(view, busy);
        ImGui::Separator();
        draw_processes(view.status);
    }

private:
    void take_defaults(const memory::FreeContext& context) {
        actions_ = memory::list_actions(context);
        if (!ticks_set_) {
            for (std::size_t index{0U}; index < actions_.size(); ++index) {
                ticks_[index] = actions_[index].ticked_by_default && actions_[index].available;
            }
            ticks_set_ = true;
        }
    }

    void draw_free(const memory::JobView& view, const bool busy) {
        ImGui::TextUnformatted(tr("Free up").data());
        std::vector<memory::FreeAction> chosen{};
        for (std::size_t index{0U}; index < actions_.size(); ++index) {
            const memory::ActionInfo& action{actions_[index]};
            ImGui::BeginDisabled(!action.available);
            ImGui::PushID(static_cast<int>(index));
            static_cast<void>(ImGui::Checkbox(action.title.c_str(), &ticks_[index]));
            ImGui::PopID();
            ImGui::EndDisabled();
            if (!action.available && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", action.why_not.c_str());
            }
            ImGui::Indent();
            note(action.available ? action.what : fill(tr("{0} Not here: {1}."), {action.what, action.why_not}));
            ImGui::Unindent();
            if (action.available && ticks_[index]) {
                chosen.push_back(action.action);
            }
        }
        ImGui::BeginDisabled(busy || chosen.empty());
        if (ImGui::Button((std::string{tr("Free up")} + "##free").c_str())) {
            static_cast<void>(job_.free(chosen, kTop));
        }
        ImGui::EndDisabled();
        if (busy) {
            ImGui::SameLine();
            ImGui::TextUnformatted(tr("Working...").data());
        }
        if (view.frees > 0U) {
            for (const memory::ActionResult& result : view.freed.actions) {
                if (takt::is_ok(result.status)) {
                    text(result.message);
                } else {
                    ImGui::TextColored(kErrorColour, "%s", fill(tr("Not done: {0}"), {result.message}).c_str());
                }
            }
            text(memory::before_after_line(view.freed));
            note(std::string{tr("Freed memory is used again as programs run and read files: that is what it is for.")});
        }
    }

    memory::MemoryJob job_;
    double last_refresh_{-kRefreshSeconds};
    std::vector<memory::ActionInfo> actions_;
    std::array<bool, memory::kFreeActionCount> ticks_{};
    bool ticks_set_{false};
};

}  // namespace

takt::Status register_memory_panels(GuiContext& context) noexcept {
    context.panels.push_back(std::make_unique<MemoryPanel>());
    return takt::Status::kOk;
}

}  // namespace house::gui
