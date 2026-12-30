// The Fleet panel: several servers at a glance (docs/FEATURES.md, 9, item 8). The person types servers (the recent
// ones are filled in) or a hosts file and asks; a FleetJob thread loads the list, reads the file and runs ssh, and
// the panel only draws and polls. It only reads, there and here.

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "core/store/servers.hpp"
#include "core/text.hpp"
#include "features/fleet/fleet.hpp"
#include "features/fleet/fleet_format.hpp"
#include "features/fleet/fleet_job.hpp"
#include "features/fleet/fleet_panel.hpp"
#include "gui/gui_context.hpp"
#include "gui/remote_hosts.hpp"

namespace house::gui {

using core::tr;

namespace {

const ImVec4 kWarningColour{1.0F, 0.8F, 0.35F, 1.0F};
const ImVec4 kNoteColour{0.65F, 0.65F, 0.65F, 1.0F};
constexpr std::size_t kServersCapacity{4096U};
constexpr std::size_t kPathCapacity{1024U};
constexpr int kColumns{5};

void note(const std::string& line) {
    ImGui::PushStyleColor(ImGuiCol_Text, kNoteColour);
    ImGui::TextWrapped("%s", line.c_str());
    ImGui::PopStyleColor();
}

/// The recent servers' destinations, read on the job's thread.
[[nodiscard]] std::vector<std::string> recent_destinations() {
    std::vector<std::string> destinations{};
    std::string path{};
    std::string error{};
    std::vector<core::RemoteHost> hosts{};
    if (locate_user_hosts_file(path, error) && takt::is_ok(core::read_hosts(path, hosts))) {
        for (const core::RemoteHost& host : hosts) {
            destinations.push_back(host.destination);
        }
    }
    return destinations;
}

/// @return @p buffer's text (it always ends in a NUL: ImGui keeps one).
template <std::size_t N>
[[nodiscard]] std::string text_of(const std::array<char, N>& buffer) {
    return std::string{buffer.data(), ::strnlen(buffer.data(), buffer.size())};
}

template <std::size_t N>
void set_text(std::array<char, N>& buffer, const std::string& text) {
    const std::size_t size{std::min(text.size(), N - 1U)};
    std::copy_n(text.begin(), size, buffer.begin());
    buffer[size] = '\0';
}

void draw_cell(const std::string& text, const bool warning) {
    ImGui::TableNextColumn();
    if (warning) {
        ImGui::PushStyleColor(ImGuiCol_Text, kWarningColour);
    }
    ImGui::TextWrapped("%s", text.c_str());
    if (warning) {
        ImGui::PopStyleColor();
    }
}

void draw_results(const std::vector<fleet::HostResult>& results) {
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                     ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY};
    const ImVec2 size{0.0F, -ImGui::GetFrameHeightWithSpacing() * 4.0F};
    if (!ImGui::BeginTable("fleet", kColumns, kFlags, size)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    const std::vector<std::string> headings{fleet::headings()};
    constexpr std::array<float, kColumns> kWeights{1.5F, 1.0F, 1.2F, 2.0F, 0.6F};
    for (std::size_t index{0U}; index < headings.size(); ++index) {
        ImGui::TableSetupColumn(headings[index].c_str(), ImGuiTableColumnFlags_WidthStretch, kWeights[index]);
    }
    ImGui::TableHeadersRow();
    for (const fleet::HostResult& result : results) {
        const fleet::Row row{fleet::row_of(result)};
        ImGui::TableNextRow();
        draw_cell(row.server, false);
        if (!row.problem.empty()) {
            // Why it did not answer, across the other columns' space.
            draw_cell(row.problem, true);
            for (int column{2}; column < kColumns; ++column) {
                ImGui::TableNextColumn();
            }
            continue;
        }
        draw_cell(row.could_free, false);
        draw_cell(row.lowest_space, false);
        draw_cell(row.restarts, row.restarts != tr("none"));
        draw_cell(row.reboot, result.summary.restart.reboot);
    }
    ImGui::EndTable();
}

class FleetPanel final : public Panel {
public:
    FleetPanel() : job_{recent_destinations} {}

    [[nodiscard]] std::string_view title() const noexcept override {
        return "Fleet";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Fleet");
    }

    void draw() noexcept override {
        if (!asked_recent_) {
            asked_recent_ = job_.load_recent();
        }
        const fleet::FleetView view{job_.view()};
        if (view.recent_loaded && !filled_) {
            filled_ = true;
            if (servers_[0] == '\0') {
                std::string list{};
                for (const std::string& destination : view.recent) {
                    list += list.empty() ? "" : ", ";
                    list += destination;
                }
                set_text(servers_, list);
            }
        }
        const bool busy{job_.busy()};
        draw_form(busy);
        if (!view.problems.empty()) {
            ImGui::Separator();
            for (const std::string& problem : view.problems) {
                ImGui::PushStyleColor(ImGuiCol_Text, kWarningColour);
                ImGui::TextWrapped("%s", problem.c_str());
                ImGui::PopStyleColor();
            }
        }
        if (view.runs == 0U) {
            return;
        }
        ImGui::Separator();
        if (view.cancelled) {
            note(std::string{tr("Stopped: the servers that had not answered are marked as cancelled.")});
        }
        draw_results(view.results);
        const std::string totals{fleet::totals_text(fleet::add_up(view.results))};
        ImGui::TextWrapped("%s", totals.c_str());
        if (ImGui::Button(tr("Copy as JSON").data())) {
            const std::string json{fleet::render_json(view.results)};
            ImGui::SetClipboardText(json.c_str());
        }
    }

private:
    void draw_form(const bool busy) {
        ImGui::BeginDisabled(busy);
        ImGui::SetNextItemWidth(-1.0F);
        static_cast<void>(ImGui::InputTextWithHint("##servers", tr("Servers: web1, user@db, an ssh alias...").data(),
                                                   servers_.data(), servers_.size()));
        ImGui::SetNextItemWidth(-1.0F);
        static_cast<void>(ImGui::InputTextWithHint("##hosts", tr("Hosts file (optional): one server per line").data(),
                                                   hosts_file_.data(), hosts_file_.size()));
        static_cast<void>(ImGui::Checkbox(tr("As administrator (sudo -n)").data(), &sudo_));
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", tr("sudo there must allow housewerk without a password").data());
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0F);
        static_cast<void>(
            ImGui::SliderInt(tr("at a time").data(), &parallel_, 1, static_cast<int>(fleet::kMaxParallel)));
        if (ImGui::Button(tr("Ask the servers").data())) {
            fleet::FleetRequest request{};
            request.servers = text_of(servers_);
            request.hosts_file = text_of(hosts_file_);
            request.sudo = sudo_;
            request.parallel = static_cast<std::size_t>(std::max(parallel_, 1));
            static_cast<void>(job_.start(std::move(request)));
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!busy);
        if (ImGui::Button(tr("Stop").data())) {
            job_.stop();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        note(busy ? std::string{tr("Asking... each server scans before it answers.")}
                  : std::string{
                        tr("Runs `housewerk summary` on each server over ssh, with an ssh key or ssh-agent only, "
                           "to servers already in known_hosts. Housewerk only looks, there and here.")});
    }

    fleet::FleetJob job_;
    bool asked_recent_{false};
    bool filled_{false};
    std::array<char, kServersCapacity> servers_{};
    std::array<char, kPathCapacity> hosts_file_{};
    bool sudo_{false};
    int parallel_{static_cast<int>(fleet::kDefaultParallel)};
};

}  // namespace

takt::Status register_fleet_panels(GuiContext& context) noexcept {
    context.panels.push_back(std::make_unique<FleetPanel>());
    return takt::Status::kOk;
}

}  // namespace house::gui
