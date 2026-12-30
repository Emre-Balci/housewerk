// The Updates panel: the opt-in setting for the weekly check for a newer Housewerk, and a notice when the last check
// found one. The setting and the check run on an UpdateJob thread; the panel only draws and polls. It never
// downloads or installs anything.

#include <imgui.h>

#include <unistd.h>

#include <memory>
#include <string>

#include "core/app_info.hpp"
#include "core/text.hpp"
#include "features/update/update.hpp"
#include "features/update/update_job.hpp"
#include "gui/gui_context.hpp"

namespace house::gui {

using core::fill;
using core::tr;

[[nodiscard]] takt::Status register_update_panels(GuiContext& context) noexcept;

namespace {

class UpdatePanel final : public Panel {
public:
    UpdatePanel()
        : job_{[]() { return update::own_settings_file(); }, []() { return update::check_online(core::version()); },
               ::geteuid() == 0U} {}

    [[nodiscard]] std::string_view title() const noexcept override {
        return "Updates";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Updates");
    }

    void draw() noexcept override {
        if (!asked_) {
            asked_ = job_.load();
        }
        if (job_.finished() != seen_) {
            outcome_ = job_.outcome();
            seen_ = job_.finished();
        }
        const bool busy{job_.busy()};
        bool enabled{outcome_.enabled};
        ImGui::BeginDisabled(busy || !outcome_.done || !outcome_.ok);
        if (ImGui::Checkbox(tr("Check for a newer Housewerk once a week").data(), &enabled)) {
            static_cast<void>(job_.set_enabled(enabled));
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled(
            "%s", fill(tr("Off until you turn it on. When on, the window sends one request to GitHub (api.github.com) "
                          "at most once a week, with only \"housewerk/{0}\" as its User-Agent: no user name, machine "
                          "data or cookies. It never downloads or installs anything; it tells you that a newer "
                          "version exists. `housewerk update-check` checks on request."),
                       {core::version()})
                      .c_str());
        if (busy) {
            ImGui::TextDisabled("%s", tr("Working...").data());
        }
        if (!outcome_.message.empty()) {
            ImGui::TextColored(ImVec4{1.0F, 0.45F, 0.45F, 1.0F}, "%s", outcome_.message.c_str());
        }
        if (outcome_.checked) {
            if (update::has_notice(outcome_)) {
                ImGui::Separator();
                ImGui::TextWrapped("%s", outcome_.result.message.c_str());
            } else {
                ImGui::TextDisabled("%s", outcome_.result.message.c_str());
            }
        }
    }

private:
    update::UpdateJob job_;
    bool asked_{false};
    std::uint64_t seen_{0U};
    update::JobOutcome outcome_;
};

}  // namespace

takt::Status register_update_panels(GuiContext& context) noexcept {
    context.panels.push_back(std::make_unique<UpdatePanel>());
    return takt::Status::kOk;
}

}  // namespace house::gui
