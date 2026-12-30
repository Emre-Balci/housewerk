#include "gui/engine_menu.hpp"

#include <imgui.h>

#include <cfloat>
#include <cstddef>
#include <cstring>
#include <utility>

#include "core/text.hpp"
#include "gui/label.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr float kDialogWrapEms{32.0F};

void tooltip(const std::string_view text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * kDialogWrapEms);
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

}  // namespace

EngineMenu::EngineMenu(const bool can_elevate, const bool can_ssh, std::unique_ptr<RecentHostsFile> file)
    : can_elevate_{can_elevate}, can_ssh_{can_ssh}, file_{std::move(file)} {}

void EngineMenu::update(const AppState& state) {
    if (file_ != nullptr) {
        for (HostsEvent& event : file_->poll()) {
            if (event.loaded) {
                // Servers connected to before the file was read stay first.
                std::vector<RemoteHost> merged{std::move(event.hosts)};
                for (std::size_t index{recent_.size()}; index > 0U; --index) {
                    remember_host(merged, recent_[index - 1U]);
                }
                recent_ = std::move(merged);
            }
            if (!event.error.empty()) {
                file_error_ = std::move(event.error);
            }
        }
    }
    if (!remembered_ && (state.engine == EngineState::kReady)) {
        remembered_ = true;
        remember_host(recent_, current_.remote);
        if (file_ != nullptr) {
            file_->save(recent_);
        }
    }
}

bool EngineMenu::draw_menu(const AppState& state, EngineChoice& next) {
    bool chosen{false};
    if (!ImGui::BeginMenu(tr("Engine").data())) {
        return chosen;
    }
    const bool idle{state.cleaning == 0U};
    const EngineKind kind{current_.kind};
    if (ImGui::MenuItem(tr("This computer").data(), nullptr, kind == EngineKind::kOwn,
                        idle && (kind != EngineKind::kOwn))) {
        next = EngineChoice{};
        chosen = true;
    }
    tooltip(tr("The engine runs in this window, as you: your own items."));
    if (ImGui::MenuItem(tr("This computer as administrator").data(), nullptr, kind == EngineKind::kRoot,
                        idle && can_elevate_ && (kind != EngineKind::kRoot))) {
        next = EngineChoice{EngineKind::kRoot, RemoteHost{}};
        chosen = true;
    }
    tooltip(can_elevate_ ? tr("Asks for an administrator's password (pkexec), then scans system items and every "
                              "user's items too. The window stays yours.")
                         : tr("pkexec is not installed, or the window already runs as root."));
    ImGui::Separator();
    for (std::size_t index{0U}; index < recent_.size(); ++index) {
        const RemoteHost& host{recent_[index]};
        const bool in_use{(kind == EngineKind::kRemote) && (current_.remote == host)};
        const std::string label{with_id(remote_label(host), "server_" + std::to_string(index))};
        if (ImGui::MenuItem(label.c_str(), nullptr, in_use, idle && can_ssh_ && !in_use)) {
            next = EngineChoice{EngineKind::kRemote, host};
            chosen = true;
        }
    }
    if (ImGui::MenuItem(tr("Connect to a server...").data(), nullptr, false, idle && can_ssh_)) {
        open_dialog_ = true;
    }
    tooltip(can_ssh_ ? tr("Cleans another machine through ssh: Housewerk must be installed there. The window's other "
                          "panels go on showing this computer.")
                     : tr("ssh is not installed (/usr/bin/ssh)."));
    if (!file_error_.empty()) {
        ImGui::TextDisabled("%s", file_error_.c_str());
    }
    ImGui::EndMenu();
    return chosen;
}

bool EngineMenu::draw_dialog(EngineChoice& next) {
    const std::string popup{with_id(tr("Connect to a server"), "connect_popup")};
    if (open_dialog_) {
        open_dialog_ = false;
        ImGui::OpenPopup(popup.c_str());
    }
    bool chosen{false};
    if (!ImGui::BeginPopupModal(popup.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return chosen;
    }
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * kDialogWrapEms);
    ImGui::TextUnformatted(tr("The window runs `housewerk serve --stdio` on the server through ssh, with your ssh key "
                              "or ssh-agent (it cannot ask for a password). Connect once with ssh in a terminal "
                              "first, so the server is in known_hosts.")
                               .data());
    ImGui::PopTextWrapPos();
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool entered{ImGui::InputTextWithHint("##destination", tr("user@server").data(), destination_.data(),
                                                destination_.size(), ImGuiInputTextFlags_EnterReturnsTrue)};
    ImGui::Checkbox(tr("As administrator (sudo -n)").data(), &administrator_);
    tooltip(
        tr("Runs the engine as root on the server through sudo, which must allow housewerk without a password. "
           "Without it, the engine runs as the account ssh signs in to."));
    const std::string destination{destination_.data(), ::strnlen(destination_.data(), destination_.size())};
    const std::string problem{destination_problem(destination)};
    if (!destination.empty() && !problem.empty()) {
        ImGui::TextUnformatted(problem.c_str());
    }
    ImGui::BeginDisabled(!problem.empty());
    if (ImGui::Button(tr("Connect").data()) || (entered && problem.empty())) {
        next = EngineChoice{EngineKind::kRemote, RemoteHost{destination, administrator_}};
        chosen = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel").data()) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return chosen;
}

void EngineMenu::using_engine(const EngineChoice& choice) {
    current_ = choice;
    remembered_ = choice.kind != EngineKind::kRemote;
}

std::string local_panel_note(const RemoteHost& host) {
    return fill(tr("This panel shows this computer, not {0}: only the cleaner works on the server."),
                {host.destination});
}

}  // namespace house::gui
