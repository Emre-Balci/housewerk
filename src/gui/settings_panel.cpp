#include "gui/settings_panel.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/text.hpp"
#include "gui/label.hpp"
#include "gui/settings_store.hpp"
#include "gui/settings_view.hpp"
#include "server/engine_setup.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr ImVec4 kErrorColor{1.0F, 0.45F, 0.45F, 1.0F};
constexpr ImVec4 kGoodColor{0.55F, 0.85F, 0.55F, 1.0F};
constexpr std::size_t kMaxShownProblems{20U};
constexpr std::size_t kMaxFolders{1000U};
constexpr float kEditorLines{9.0F};

void text(const std::string& line) {
    ImGui::TextUnformatted(line.c_str());
}

/// Lets ImGui grow a std::string while the user types (the string must be the one it was given).
int grow_string(ImGuiInputTextCallbackData* const data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* const target{static_cast<std::string*>(data->UserData)};
        target->resize(static_cast<std::size_t>(data->BufTextLen));
        data->Buf = target->data();
    }
    return 0;
}

/// @return true when the user changed @p value.
[[nodiscard]] bool edit_multiline(const char* const label, std::string& value, const ImVec2& size) {
    return ImGui::InputTextMultiline(label, value.data(), value.capacity() + 1U, size,
                                     ImGuiInputTextFlags_CallbackResize, grow_string, &value);
}

/// @p hint: a tr() text, followed by a NUL as ImGui needs (core/text.hpp).
[[nodiscard]] bool edit_line(const char* const label, const std::string_view hint, std::string& value) {
    return ImGui::InputTextWithHint(label, hint.data(), value.data(), value.capacity() + 1U,
                                    ImGuiInputTextFlags_CallbackResize, grow_string, &value);
}

void draw_problems(const TextCheck& check) {
    std::size_t shown{0U};
    for (const Problem& problem : check.problems) {
        if (shown == kMaxShownProblems) {
            text(fill(tr("... and {0} more"), {std::to_string(check.problems.size() - shown)}));
            break;
        }
        ImGui::TextColored(kErrorColor, "%s", problem_text(problem).c_str());
        ++shown;
    }
}

[[nodiscard]] ImVec2 editor_size() {
    return ImVec2{-1.0F, ImGui::GetTextLineHeight() * kEditorLines};
}

/// The opener of the real window: the user's locations, and the registries every handler of this program is in.
[[nodiscard]] bool open_user_setup(StoreSetup& setup, std::string& error) {
    if (!open_user_locations(setup, error)) {
        return false;
    }
    auto registries{std::make_shared<core::Registries>()};
    std::vector<core::LoadIssue> issues{};
    if (!takt::is_ok(server::fill_registries(*registries, issues))) {
        error = std::string{tr("the handlers of the engine could not be registered")};
        return false;
    }
    setup.registries = std::move(registries);
    return true;
}

class SettingsPanel final : public Panel {
public:
    SettingsPanel(const AppState& state, std::function<void()> restart_engine)
        : state_{&state}, restart_engine_{std::move(restart_engine)}, store_{open_user_setup} {
        request_load();
    }

    [[nodiscard]] std::string_view title() const noexcept override {
        return "Settings";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Settings");
    }

    void draw() noexcept override {
        take_events();
        draw_toolbar();
        draw_status();
        if (!has_document_) {
            return;
        }
        if (ImGui::CollapsingHeader(with_id(tr("Settings"), "settings_header").c_str(),
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
            draw_settings();
        }
        if (ImGui::CollapsingHeader(with_id(tr("Exclusions"), "exclusions_header").c_str(),
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
            draw_exclusions();
        }
        if (ImGui::CollapsingHeader(with_id(tr("Custom items"), "custom_items_header").c_str(),
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
            draw_custom_items();
        }
    }

private:
    [[nodiscard]] bool valid() const noexcept {
        return exclusions_check_.valid && custom_check_.valid;
    }
    [[nodiscard]] bool dirty() const noexcept {
        return has_document_ && (draft_ != loaded_);
    }

    void request_load() {
        store_.load();
        ++pending_;
        message_.clear();
    }

    void recheck() {
        if (opened_) {
            exclusions_check_ = check_exclusions(draft_.exclusions, setup_.environment);
            custom_check_ = check_custom_items(draft_.custom_items, *setup_.registries, setup_.environment);
        }
    }

    void take_events() {
        for (StoreEvent& event : store_.poll()) {
            switch (event.kind) {
                case StoreEventKind::kOpened:
                    setup_ = std::move(event.setup);
                    opened_ = true;
                    if (has_document_) {
                        recheck();
                    }
                    break;
                case StoreEventKind::kOpenFailed:
                    open_error_ = std::move(event.message);
                    break;
                case StoreEventKind::kLoaded:
                    finish_request();
                    loaded_ = event.document;
                    draft_ = std::move(event.document);
                    has_document_ = true;
                    failed_ = false;
                    new_folder_.clear();
                    recheck();
                    break;
                case StoreEventKind::kSaved:
                    finish_request();
                    loaded_ = saving_;
                    unapplied_ = true;
                    failed_ = false;
                    message_ = fill(tr("Saved: {0}."), {event.message});
                    break;
                case StoreEventKind::kFailed:
                    finish_request();
                    failed_ = true;
                    message_ = std::move(event.message);
                    break;
            }
        }
    }

    void finish_request() noexcept {
        if (pending_ > 0U) {
            --pending_;
        }
    }

    void save() {
        SaveRequest request{};
        request.write_settings = draft_.settings != loaded_.settings;
        request.settings = draft_.settings;
        request.write_exclusions = draft_.exclusions != loaded_.exclusions;
        request.exclusions = draft_.exclusions;
        request.write_custom_items = draft_.custom_items != loaded_.custom_items;
        request.custom_items = draft_.custom_items;
        saving_ = draft_;
        store_.save(std::move(request));
        ++pending_;
        message_.clear();
    }

    void draw_toolbar() {
        const bool idle{pending_ == 0U};
        ImGui::BeginDisabled(!idle || !dirty() || !valid());
        if (ImGui::Button(tr("Save").data())) {
            save();
        }
        ImGui::EndDisabled();
        if (dirty() && !valid() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", tr("Fix the lines marked below first.").data());
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!idle || !opened_);
        if (ImGui::Button(tr("Revert").data())) {
            request_load();
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", tr("Reads the files again and drops your edits.").data());
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!unapplied_ || (state_->cleaning != 0U) || !restart_engine_);
        if (ImGui::Button(tr("Apply now").data())) {
            unapplied_ = false;
            restart_engine_();
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", tr("The open engine read the files when it started. This restarts it, and scans "
                                       "again. An engine running as administrator asks for the password again.")
                                        .data());
        }
    }

    void draw_status() {
        if (!open_error_.empty()) {
            ImGui::TextColored(kErrorColor, "%s", open_error_.c_str());
        } else if (pending_ > 0U) {
            text(std::string{tr("Working on the files...")});
        } else if (!message_.empty()) {
            ImGui::TextColored(failed_ ? kErrorColor : kGoodColor, "%s", message_.c_str());
        } else if (unapplied_ && !dirty()) {
            text(std::string{tr("Saved. The open engine still uses the old files: Apply now restarts it.")});
        } else if (dirty()) {
            text(std::string{tr("You have changes that are not saved.")});
        } else if (has_document_) {
            text(fill(tr("Your files are in {0}"), {setup_.locations.config_dir}));
        } else {
            // The first load has not ended.
        }
    }

    void draw_settings() {
        SettingsEdit& edit{draft_.settings};
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0F);
        int days{static_cast<int>(edit.default_min_age_days)};
        if (ImGui::InputInt(tr("Keep files younger than (days)").data(), &days)) {
            days = std::clamp(days, 0, static_cast<int>(kMaxAgeDays));
            edit.default_min_age_days = static_cast<std::uint32_t>(days);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", tr("The default age filter of a clean: files younger than this are kept. 0 keeps "
                                       "nothing back.")
                                        .data());
        }
        static_cast<void>(
            ImGui::Checkbox(tr("Show items whose files are not on this computer").data(), &edit.show_absent));
        static_cast<void>(
            ImGui::Checkbox(tr("Large, old and duplicate files as cleaner items").data(), &edit.finder_items));
        text(
            std::string{tr("Looks in Downloads, Documents, Pictures, Videos, Music and Desktop when the list is "
                           "scanned (reading duplicates takes a while). Never ticked; cleaned into the trash.")});
        ImGui::Spacing();
        text(std::string{tr("Project folders, scanned for stale build output:")});
        std::size_t remove{edit.project_folders.size()};
        for (std::size_t index{0U}; index < edit.project_folders.size(); ++index) {
            ImGui::PushID(static_cast<int>(index));
            if (ImGui::SmallButton(tr("Remove").data())) {
                remove = index;
            }
            ImGui::SameLine();
            text(edit.project_folders[index]);
            ImGui::PopID();
        }
        if (remove < edit.project_folders.size()) {
            edit.project_folders.erase(edit.project_folders.begin() + static_cast<std::ptrdiff_t>(remove));
        }
        if (edit.project_folders.empty()) {
            text(std::string{tr("(none)")});
        }
        draw_folder_input();
        ImGui::Spacing();
    }

    void draw_folder_input() {
        const FolderCheck check{check_project_folder(new_folder_, setup_.environment, draft_.settings.project_folders)};
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 24.0F);
        static_cast<void>(edit_line("##folder", tr("A folder, such as ~/projects"), new_folder_));
        ImGui::SameLine();
        const bool full{draft_.settings.project_folders.size() >= kMaxFolders};
        ImGui::BeginDisabled(!check.problem.empty() || full);
        if (ImGui::Button(tr("Add folder").data())) {
            draft_.settings.project_folders.push_back(check.path);
            new_folder_.clear();
        }
        ImGui::EndDisabled();
        if (!new_folder_.empty() && !check.problem.empty()) {
            ImGui::TextColored(kErrorColor, "%s", check.problem.c_str());
        }
    }

    void draw_exclusions() {
        text(std::string{
            tr("One path or item:ID per line; # starts a comment. ~ and $VARIABLES are expanded for you.")});
        if (edit_multiline("##exclusions", draft_.exclusions, editor_size())) {
            recheck();
        }
        if (exclusions_check_.valid) {
            text(fill(tr("{0} entries, all understood."), {std::to_string(exclusions_check_.entries)}));
        } else {
            draw_problems(exclusions_check_);
        }
    }

    void draw_custom_items() {
        text(
            std::string{tr("Your own items, as JSON (see docs/FEATURES.md). Paths in protected places are refused "
                           "when a clean is planned.")});
        if (edit_multiline("##custom", draft_.custom_items, editor_size())) {
            recheck();
        }
        if (custom_check_.valid) {
            text(fill(tr("{0} items, all understood."), {std::to_string(custom_check_.entries)}));
        } else {
            draw_problems(custom_check_);
        }
    }

    const AppState* state_;
    std::function<void()> restart_engine_;
    SettingsStore store_;
    StoreSetup setup_;
    bool opened_{false};
    std::string open_error_;
    bool has_document_{false};
    SettingsDocument loaded_;  ///< what is on disk, as far as this panel knows
    SettingsDocument draft_;   ///< what the editors show
    SettingsDocument saving_;  ///< what the running save writes
    TextCheck exclusions_check_;
    TextCheck custom_check_;
    std::string new_folder_;
    std::string message_;
    bool failed_{false};
    bool unapplied_{false};  ///< saved, and the open engine has not been restarted since
    std::uint32_t pending_{0U};
};

}  // namespace

std::unique_ptr<Panel> make_settings_panel(const AppState& state, std::function<void()> restart_engine) {
    return std::make_unique<SettingsPanel>(state, std::move(restart_engine));
}

}  // namespace house::gui
