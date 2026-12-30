// The Network panel: what each interface and program moves, the ports in use, the connections and who is connected,
// refreshed every two seconds. Reading runs on a NetworkJob thread; the panel only draws and polls. The window never
// runs as root, so other users' programs stay hidden, and the panel says how to see them.

#include <imgui.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <memory>
#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/format.hpp"
#include "core/text.hpp"
#include "features/network/network.hpp"
#include "features/network/network_format.hpp"
#include "features/network/network_job.hpp"
#include "features/network/network_panel.hpp"
#include "features/network/network_watch.hpp"
#include "gui/gui_context.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr double kRefreshSeconds{1.0};
constexpr float kGraphLines{4.0F};
constexpr std::size_t kFilterBytes{128U};
constexpr ImGuiTableFlags kTableFlags{ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_Resizable};
const ImVec4 kNoteColour{0.65F, 0.65F, 0.65F, 1.0F};

void note(const std::string& line) {
    ImGui::PushStyleColor(ImGuiCol_Text, kNoteColour);
    ImGui::TextWrapped("%s", line.c_str());
    ImGui::PopStyleColor();
}

void cell(const std::string& text) {
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(text.c_str());
}

void headers(const std::vector<std::string_view>& titles) {
    for (const std::string_view title : titles) {
        ImGui::TableSetupColumn(title.data());
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
}

/// Case-sensitive match of the filter against any of a row's texts; an empty filter matches everything.
[[nodiscard]] bool matches(const std::string& filter, const std::vector<std::string>& texts) {
    if (filter.empty()) {
        return true;
    }
    return std::any_of(texts.begin(), texts.end(),
                       [&filter](const std::string& text) { return text.find(filter) != std::string::npos; });
}

/// Rates as ImGui plots them.
[[nodiscard]] std::vector<float> as_floats(const std::vector<std::uint64_t>& values) {
    std::vector<float> points{};
    points.reserve(values.size());
    for (const std::uint64_t value : values) {
        points.push_back(static_cast<float>(value));
    }
    return points;
}

class NetworkPanel final : public Panel {
public:
    NetworkPanel() : job_{network::JobSources{}, ::getuid(), ::geteuid() == 0U} {}

    [[nodiscard]] std::string_view title() const noexcept override {
        return "Network";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Network");
    }

    void draw() noexcept override {
        const double now{ImGui::GetTime()};
        if (!paused_ && ((now - last_refresh_) >= kRefreshSeconds)) {
            if (job_.refresh(all_)) {
                last_refresh_ = now;
            }
        }
        const network::JobView view{job_.view()};
        static_cast<void>(ImGui::Checkbox(tr("Pause").data(), &paused_));
        ImGui::SameLine();
        static_cast<void>(ImGui::Checkbox(tr("Closing connections too").data(), &all_));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0F);
        static_cast<void>(ImGui::InputTextWithHint("##filter", tr("Filter").data(), filter_.data(), filter_.size()));
        if (view.refreshes == 0U) {
            ImGui::TextUnformatted(tr("Reading...").data());
            return;
        }
        const network::Report& report{view.report};
        take_sample(view);
        const std::string filter{filter_.data()};
        if (ImGui::BeginTabBar("network")) {
            if (ImGui::BeginTabItem(tr("Usage").data())) {
                draw_graphs(report);
                draw_usage(report, filter);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(tr("Ports in use").data())) {
                draw_ports(report, filter);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(tr("Connections").data())) {
                draw_connections(report, filter);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(tr("Who is connected").data())) {
                draw_who(report, filter);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }

private:
    /// Notes under the tables: what could not be seen. The window never runs as root, so the way to see other
    /// users' programs is the command line.
    static void draw_notes(const network::Report& report) {
        for (const std::string& line : network::report_notes(report)) {
            note(line);
        }
        if (report.hidden_sockets > 0U) {
            note(std::string{tr("To see them, run in a terminal: sudo housewerk network")});
        }
    }

    /// Adds the totals of each new refresh (with rates) to the history the graphs show.
    void take_sample(const network::JobView& view) {
        if ((view.refreshes != sampled_) && (view.report.seconds > 0.0)) {
            history_.add(network::watch_sample(view.report, 0, 0U));
        }
        sampled_ = view.refreshes;
    }

    /// What comes in and goes out, live: the last two minutes, one point a refresh, scaled to their peak.
    void draw_graphs(const network::Report& report) const {
        const float height{ImGui::GetTextLineHeight() * kGraphLines};
        const float width{(ImGui::GetContentRegionAvail().x * 0.5F) - ImGui::GetStyle().ItemSpacing.x};
        const std::vector<float> received{as_floats(history_.received())};
        const std::vector<float> sent{as_floats(history_.sent())};
        const network::WatchSample now{network::watch_sample(report, 0, 0U)};
        const std::string in{fill(tr("In {0} (peak {1})"), {network::rate_text(now.received_per_second),
                                                            network::rate_text(history_.peak_received())})};
        const std::string out{fill(tr("Out {0} (peak {1})"), {network::rate_text(now.sent_per_second),
                                                              network::rate_text(history_.peak_sent())})};
        ImGui::PlotLines("##in", received.data(), static_cast<int>(received.size()), 0, in.c_str(), 0.0F, FLT_MAX,
                         ImVec2{width, height});
        ImGui::SameLine();
        ImGui::PlotLines("##out", sent.data(), static_cast<int>(sent.size()), 0, out.c_str(), 0.0F, FLT_MAX,
                         ImVec2{width, height});
    }

    static void draw_usage(const network::Report& report, const std::string& filter) {
        draw_interfaces(report, filter);
        draw_processes(report, filter);
        draw_notes(report);
    }

    static void draw_interfaces(const network::Report& report, const std::string& filter) {
        const float height{ImGui::GetContentRegionAvail().y * 0.4F};
        if (ImGui::BeginTable("interfaces", 8, kTableFlags, ImVec2{0.0F, height})) {
            headers({tr("Interface"), tr("State"), tr("Receiving"), tr("Sending"), tr("Received"), tr("Sent"),
                     tr("Errors"), tr("Dropped")});
            for (const network::InterfaceUsage& row : report.interfaces) {
                if (!matches(filter, {row.name, row.state})) {
                    continue;
                }
                ImGui::TableNextRow();
                cell(row.name);
                cell(row.state.empty() ? std::string{"-"} : row.state);
                cell(row.has_rates ? network::rate_text(row.received_per_second) : std::string{"-"});
                cell(row.has_rates ? network::rate_text(row.sent_per_second) : std::string{"-"});
                cell(core::format_bytes(row.received_bytes));
                cell(core::format_bytes(row.sent_bytes));
                cell(std::to_string(row.errors));
                cell(std::to_string(row.dropped));
            }
            ImGui::EndTable();
        }
    }

    static void draw_processes(const network::Report& report, const std::string& filter) {
        if (ImGui::BeginTable("processes", 7, kTableFlags, ImVec2{0.0F, -ImGui::GetFrameHeightWithSpacing() * 2.0F})) {
            headers({tr("PID"), tr("Program"), tr("User"), tr("Connections"), tr("Listening"), tr("Receiving"),
                     tr("Sending")});
            for (const network::ProcessUsage& row : report.processes) {
                if (!matches(filter, {row.name, row.user, std::to_string(row.pid)})) {
                    continue;
                }
                ImGui::TableNextRow();
                cell(std::to_string(row.pid));
                cell(row.name);
                cell(row.user);
                cell(std::to_string(row.connections));
                cell(std::to_string(row.listening));
                cell(row.has_rates ? network::rate_text(row.received_per_second) : std::string{"-"});
                cell(row.has_rates ? network::rate_text(row.sent_per_second) : std::string{"-"});
            }
            ImGui::EndTable();
        }
    }

    static void draw_ports(const network::Report& report, const std::string& filter) {
        if (ImGui::BeginTable("ports", 6, kTableFlags, ImVec2{0.0F, -ImGui::GetFrameHeightWithSpacing() * 2.0F})) {
            headers({tr("Port"), tr("Protocol"), tr("Address"), tr("Program"), tr("User"), tr("Connections")});
            for (const network::ListeningPort& row : report.ports) {
                std::string address{(row.local.address == "*") ? std::string{tr("every address")} : row.local.address};
                if (row.loopback) {
                    address += " " + std::string{tr("(this machine only)")};
                }
                const std::string owners{network::owners_text(row.owners)};
                if (!matches(filter, {std::to_string(row.local.port), address, owners, row.user})) {
                    continue;
                }
                ImGui::TableNextRow();
                cell(std::to_string(row.local.port));
                cell(network::protocol_name(row.protocol));
                cell(address);
                cell(owners);
                cell(row.user);
                cell((row.protocol == platform::SocketProtocol::kTcp) ? std::to_string(row.connections)
                                                                      : std::string{"-"});
            }
            ImGui::EndTable();
        }
        draw_notes(report);
    }

    void draw_connections(const network::Report& report, const std::string& filter) {
        if (ImGui::BeginTable("connections", 9, kTableFlags,
                              ImVec2{0.0F, -ImGui::GetFrameHeightWithSpacing() * 2.0F})) {
            headers({tr("Protocol"), tr("Local"), tr("Remote"), tr("State"), tr("Direction"), tr("Program"), tr("User"),
                     tr("Rate"), ""});
            int index{0};
            for (const network::Connection& row : report.connections) {
                ++index;
                const std::string local{network::endpoint_text(row.local)};
                const std::string remote{network::endpoint_text(row.remote)};
                const std::string owners{network::owners_text(row.owners)};
                if (!matches(filter, {local, remote, owners, row.user, network::state_name(row.state)})) {
                    continue;
                }
                std::string direction{row.inbound ? tr("in") : tr("out")};
                if (row.loopback) {
                    direction = std::string{tr("this machine")};
                }
                ImGui::TableNextRow();
                cell(network::protocol_name(row.protocol));
                cell(local);
                cell(remote);
                cell(network::state_name(row.state));
                cell(direction);
                cell(owners);
                cell(row.user);
                cell(row.has_rate ? network::rate_text(row.bytes_per_second) : std::string{"-"});
                close_button(row, local, remote, index);
            }
            ImGui::EndTable();
        }
        draw_close_popup();
        draw_notes(report);
    }

    /// "Close...": the window never runs as root, and closing a connection needs root, so it offers the command
    /// that does it (which looks the connection up again, refuses the session it runs in, and asks first).
    void close_button(const network::Connection& row, const std::string& local, const std::string& remote,
                      const int index) {
        ImGui::TableNextColumn();
        if ((row.protocol != platform::SocketProtocol::kTcp) ||
            (row.state == static_cast<std::uint8_t>(platform::SocketState::kTimeWait))) {
            return;
        }
        ImGui::PushID(index);
        if (ImGui::SmallButton(tr("Close...").data())) {
            // Quoted: an IPv6 end has brackets, which a shell reads as a pattern.
            close_command_ = "sudo housewerk close-connection '--local=" + local + "' '--remote=" + remote + "'";
            close_what_ = local + " -> " + remote + " (" + network::owners_text(row.owners) + ")";
            open_close_ = true;
        }
        ImGui::PopID();
    }

    void draw_close_popup() {
        if (open_close_) {
            ImGui::OpenPopup("close-connection");
            open_close_ = false;
        }
        if (!ImGui::BeginPopupModal("close-connection", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        ImGui::TextUnformatted(close_what_.c_str());
        note(
            std::string{tr("Closing a connection needs root, and this window never runs as root. Run this in a "
                           "terminal; it looks the connection up again and asks before closing it. The program "
                           "sees it reset and may connect again.")});
        ImGui::TextUnformatted(close_command_.c_str());
        if (ImGui::Button(tr("Copy the command").data())) {
            ImGui::SetClipboardText(close_command_.c_str());
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Cancel").data())) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    static void draw_who(const network::Report& report, const std::string& filter) {
        draw_peers(report, filter);
        draw_logins(report, filter);
        draw_notes(report);
    }

    static void draw_peers(const network::Report& report, const std::string& filter) {
        ImGui::TextUnformatted(tr("Other machines connected to this one").data());
        const float half{ImGui::GetContentRegionAvail().y * 0.5F};
        if (ImGui::BeginTable("peers", 4, kTableFlags, ImVec2{0.0F, half})) {
            headers({tr("From"), tr("Connections"), tr("To ports"), tr("Programs")});
            for (const network::Peer& row : report.peers) {
                std::string ports{};
                for (const std::uint16_t port : row.ports) {
                    ports += (ports.empty() ? "" : ", ") + std::to_string(port);
                }
                std::string programs{};
                for (const std::string& program : row.programs) {
                    programs += (programs.empty() ? "" : ", ") + program;
                }
                if (!matches(filter, {row.address, ports, programs})) {
                    continue;
                }
                ImGui::TableNextRow();
                cell(row.address);
                cell(std::to_string(row.connections));
                cell(ports);
                cell(programs.empty() ? std::string{"-"} : programs);
            }
            ImGui::EndTable();
        }
    }

    static void draw_logins(const network::Report& report, const std::string& filter) {
        ImGui::TextUnformatted(tr("Logged in").data());
        if (!report.has_logins) {
            note(std::string{tr("Not known: this system keeps no login records (/run/utmp).")});
        } else if (ImGui::BeginTable("logins", 4, kTableFlags,
                                     ImVec2{0.0F, -ImGui::GetFrameHeightWithSpacing() * 2.0F})) {
            headers({tr("User"), tr("Terminal"), tr("From"), tr("For")});
            const std::int64_t now{core::wall_now()};
            for (const network::Login& row : report.logins) {
                const std::string from{row.host.empty() ? std::string{tr("this machine")} : row.host};
                if (!matches(filter, {row.user, row.line, from})) {
                    continue;
                }
                ImGui::TableNextRow();
                cell(row.user);
                cell(row.line);
                cell(from);
                cell(network::duration_text(now - row.login_seconds));
            }
            ImGui::EndTable();
        }
    }

    network::NetworkJob job_;
    double last_refresh_{-kRefreshSeconds};
    bool paused_{false};
    bool all_{false};
    std::array<char, kFilterBytes> filter_{};
    network::WatchHistory history_{};
    std::uint64_t sampled_{0U};
    bool open_close_{false};
    std::string close_command_;
    std::string close_what_;
};

}  // namespace

takt::Status register_network_panels(GuiContext& context) noexcept {
    context.panels.push_back(std::make_unique<NetworkPanel>());
    return takt::Status::kOk;
}

}  // namespace house::gui
