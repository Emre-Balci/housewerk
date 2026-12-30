#include "gui/cleaner_panel.hpp"

#include <imgui.h>

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/format.hpp"
#include "core/text.hpp"
#include "gui/cleaner_view.hpp"
#include "gui/label.hpp"
#include "gui/plan_panel.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kSearchCapacity{128U};

[[nodiscard]] std::string size_cell(const core::Measurement& measurement) {
    std::string text{};
    switch (measurement.state) {
        case core::MeasureState::kPending:
            text = std::string{tr("...")};
            break;
        case core::MeasureState::kMeasured:
            text = measurement.upper_bound ? fill(tr("up to {0}"), {core::format_bytes(measurement.bytes)})
                                           : core::format_bytes(measurement.bytes);
            break;
        case core::MeasureState::kPartial:
            text = fill(tr("at least {0}"), {core::format_bytes(measurement.bytes)});
            break;
        case core::MeasureState::kAbsent:
            text = "-";
            break;
        case core::MeasureState::kUnavailable:
        case core::MeasureState::kFailed:
        case core::MeasureState::kCancelled:
            text = "?";
            break;
    }
    return text;
}

[[nodiscard]] std::string group_title(const core::Group group) {
    std::string title{};
    switch (group) {
        case core::Group::kSafe:
            title = std::string{tr("Safe to delete")};
            break;
        case core::Group::kDeveloper:
            title = std::string{tr("Developer caches")};
            break;
        case core::Group::kPersonal:
            title = std::string{tr("Your own files and apps")};
            break;
        case core::Group::kSystem:
            title = std::string{tr("System (needs root)")};
            break;
        case core::Group::kPackages:
            title = std::string{tr("Programs and packages")};
            break;
        case core::Group::kHidden:
            title = std::string{tr("Hidden without root")};
            break;
        case core::Group::kReference:
            title = std::string{tr("For information: never cleaned")};
            break;
    }
    return title;
}

void text(const std::string& line) {
    ImGui::TextUnformatted(line.c_str());
}

class CleanerPanel final : public Panel {
public:
    CleanerPanel(AppState& state, Backend& backend) noexcept
        : state_{&state}, backend_{&backend}, flow_{state, backend} {}

    [[nodiscard]] std::string_view title() const noexcept override {
        return kCleanerTitle;
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Cleaner");
    }

    void draw() noexcept override {
        const std::vector<ViewGroup> view{build_view(state_->rows, filter_)};
        handle_keys(view);
        draw_toolbar();
        draw_filters();
        const float details_height{ImGui::GetTextLineHeightWithSpacing() * 6.0F};
        if (ImGui::BeginChild("list", ImVec2{0.0F, -details_height}, ImGuiChildFlags_None)) {
            draw_table(view);
        }
        ImGui::EndChild();
        draw_details();
        if (flow_.draw()) {
            start_scan();  // the summary was closed: what was cleaned is gone, measure again
        }
    }

private:
    [[nodiscard]] bool busy() const noexcept {
        return (state_->scan != 0U) || (state_->planning != 0U) || (state_->cleaning != 0U);
    }
    [[nodiscard]] bool ready() const noexcept {
        return state_->engine == EngineState::kReady;
    }

    void start_scan() {
        state_->scan = backend_->scan(ScanRequest{});
        selected_ = kNone;
    }

    void plan_items(std::vector<std::string> ids) {
        flow_.request_plan(std::move(ids));
    }

    void handle_keys(const std::vector<ViewGroup>& view) {
        if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || busy() || !ready()) {
            return;
        }
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) {
            focus_search_ = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
            start_scan();
        }
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Enter)) {
            plan_items(state_->ticked_ids());
        }
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_A)) {
            for (const ViewGroup& group : view) {
                tick_group(state_->rows, group, true);
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false) && !ImGui::GetIO().WantTextInput &&
            (selected_ < state_->rows.size()) && core::group_is_cleanable(state_->rows[selected_].item.group)) {
            state_->rows[selected_].ticked = !state_->rows[selected_].ticked;
        }
    }

    void draw_toolbar() {
        ImGui::BeginDisabled(!ready() || busy());
        if (ImGui::Button(tr("Scan (F5)").data())) {
            start_scan();
        }
        ImGui::SameLine();
        const std::vector<std::string> ticked{state_->ticked_ids()};
        ImGui::BeginDisabled(ticked.empty());
        if (ImGui::Button(tr("Clean ticked... (Ctrl+Enter)").data())) {
            plan_items(ticked);
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (state_->scan != 0U) {
            if (ImGui::Button(tr("Stop").data())) {
                backend_->cancel(state_->scan);
            }
            ImGui::SameLine();
            text(std::string{tr("Scanning...")});
        } else {
            text(fill(tr("Ticked: {0} items, {1}"),
                      {std::to_string(ticked.size()), core::format_bytes(state_->ticked_bytes())}));
        }
        if (!state_->last_error.empty()) {
            ImGui::TextColored(ImVec4{1.0F, 0.45F, 0.45F, 1.0F}, "%s", state_->last_error.c_str());
        }
    }

    void draw_filters() {
        if (focus_search_) {
            ImGui::SetKeyboardFocusHere();
            focus_search_ = false;
        }
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0F);
        if (ImGui::InputTextWithHint("##search", tr("Search (Ctrl+F)").data(), search_.data(), search_.size())) {
            filter_.search = std::string{search_.data()};
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0F);
        const std::string tag_label{filter_.tag.empty() ? std::string{tr("Any tag")} : filter_.tag};
        if (ImGui::BeginCombo("##tag", tag_label.c_str())) {
            if (ImGui::Selectable(tr("Any tag").data(), filter_.tag.empty())) {
                filter_.tag.clear();
            }
            for (const std::string& tag : all_tags(state_->rows)) {
                if (ImGui::Selectable(tag.c_str(), filter_.tag == tag)) {
                    filter_.tag = tag;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        static_cast<void>(ImGui::Checkbox(tr("Hide empty").data(), &filter_.hide_empty));
    }

    void draw_table(const std::vector<ViewGroup>& view) {
        constexpr int kColumns{4};
        const ImGuiTableFlags flags{ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                                    ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Sortable};
        if (!ImGui::BeginTable("items", kColumns, flags)) {
            return;
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        const float font{ImGui::GetFontSize()};
        // The tree's indentation goes to the item column, not to the narrow column of tick boxes.
        ImGui::TableSetupColumn(
            "", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_IndentDisable,
            ImGui::GetFrameHeight());
        ImGui::TableSetupColumn(tr("Item").data(),
                                ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_IndentEnable, 3.0F);
        ImGui::TableSetupColumn(tr("Size").data(),
                                ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending,
                                font * 8.0F);
        ImGui::TableSetupColumn(tr("Note").data(), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort,
                                2.0F);
        ImGui::TableHeadersRow();
        read_sort();
        for (const ViewGroup& group : view) {
            draw_group(group);
        }
        ImGui::EndTable();
    }

    void read_sort() {
        ImGuiTableSortSpecs* const specs{ImGui::TableGetSortSpecs()};
        if ((specs != nullptr) && specs->SpecsDirty) {
            filter_.sort = SortBy::kCatalog;
            if (specs->SpecsCount > 0) {
                const ImGuiTableColumnSortSpecs& column{specs->Specs[0]};
                filter_.sort = (column.ColumnIndex == 2) ? SortBy::kSize : SortBy::kName;
                filter_.descending = column.SortDirection == ImGuiSortDirection_Descending;
            }
            specs->SpecsDirty = false;
        }
    }

    void draw_group(const ViewGroup& group) {
        ImGui::TableNextRow();
        static_cast<void>(ImGui::TableNextColumn());
        const bool cleanable{core::group_is_cleanable(group.group)};
        ImGui::PushID(static_cast<int>(group.group));
        bool all{cleanable && (group.ticked == group.rows.size())};
        ImGui::BeginDisabled(!cleanable || busy());
        if (ImGui::Checkbox("##group", &all)) {
            tick_group(state_->rows, group, all);
        }
        ImGui::EndDisabled();
        static_cast<void>(ImGui::TableNextColumn());
        const bool open{ImGui::TreeNodeEx(with_id(group_title(group.group), "group").c_str(),
                                          ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanFullWidth)};
        static_cast<void>(ImGui::TableNextColumn());
        text(core::format_bytes(group.bytes));
        static_cast<void>(ImGui::TableNextColumn());
        text(fill(tr("{0} items"), {std::to_string(group.rows.size())}));
        if (open) {
            for (const std::size_t index : group.rows) {
                draw_row(index);
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    void draw_row(const std::size_t index) {
        Row& row{state_->rows[index]};
        ImGui::PushID(static_cast<int>(index));
        ImGui::TableNextRow();
        static_cast<void>(ImGui::TableNextColumn());
        ImGui::BeginDisabled(!core::group_is_cleanable(row.item.group) || busy());
        static_cast<void>(ImGui::Checkbox("##tick", &row.ticked));
        ImGui::EndDisabled();
        static_cast<void>(ImGui::TableNextColumn());
        if (ImGui::Selectable(row.item.name.c_str(), selected_ == index, ImGuiSelectableFlags_SpanAllColumns)) {
            selected_ = index;
        }
        draw_context_menu(row, index);
        static_cast<void>(ImGui::TableNextColumn());
        text(size_cell(row.measurement));
        static_cast<void>(ImGui::TableNextColumn());
        text(row.measurement.note);
        ImGui::PopID();
    }

    void draw_context_menu(Row& row, const std::size_t index) {
        if (!ImGui::BeginPopupContextItem("row menu")) {
            return;
        }
        selected_ = index;
        const bool cleanable{core::group_is_cleanable(row.item.group)};
        ImGui::BeginDisabled(!cleanable || busy());
        if (ImGui::MenuItem(row.ticked ? tr("Untick").data() : tr("Tick").data())) {
            row.ticked = !row.ticked;
        }
        if (ImGui::MenuItem(tr("Clean only this...").data())) {
            plan_items({row.item.id});
        }
        ImGui::EndDisabled();
        if (ImGui::MenuItem(tr("Copy id").data())) {
            ImGui::SetClipboardText(row.item.id.c_str());
        }
        if (ImGui::MenuItem(tr("Copy paths").data())) {
            std::string paths{};
            for (const std::string& path : row.item.paths) {
                paths += path + "\n";
            }
            ImGui::SetClipboardText(paths.c_str());
        }
        ImGui::EndPopup();
    }

    void draw_details() {
        ImGui::Separator();
        if (selected_ >= state_->rows.size()) {
            ImGui::TextDisabled("%s", tr("Select an item to see what it is and what cleaning it does.").data());
            return;
        }
        const Row& row{state_->rows[selected_]};
        text(row.item.name + "  (" + row.item.id + ")");
        ImGui::TextWrapped("%s", row.item.description.c_str());
        std::string where{};
        for (const std::string& path : row.item.paths) {
            where += where.empty() ? path : (", " + path);
        }
        if (!where.empty()) {
            ImGui::TextDisabled("%s", where.c_str());
        }
    }

    static constexpr std::size_t kNone{static_cast<std::size_t>(-1)};

    AppState* state_;
    Backend* backend_;
    CleanFlow flow_;
    ViewFilter filter_{};
    std::array<char, kSearchCapacity> search_{};
    std::size_t selected_{kNone};
    bool focus_search_{false};
};

}  // namespace

std::unique_ptr<Panel> make_cleaner_panel(AppState& state, Backend& backend) {
    return std::make_unique<CleanerPanel>(state, backend);
}

}  // namespace house::gui
