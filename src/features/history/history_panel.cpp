// The History panel: past cleans, newest first, with totals. The file is read on a HistoryJob thread; the panel
// only draws and polls.

#include <imgui.h>

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "core/text.hpp"
#include "features/history/history_job.hpp"
#include "features/history/history_panel.hpp"
#include "features/history/history_rows.hpp"
#include "gui/gui_context.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

class HistoryPanel final : public Panel {
public:
    HistoryPanel() : job_{[]() { return history::own_history_file(); }} {}

    [[nodiscard]] std::string_view title() const noexcept override {
        return "History";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("History");
    }

    void draw() noexcept override {
        if (!asked_) {
            asked_ = job_.refresh();
        }
        const bool busy{job_.busy()};
        if (job_.finished() != seen_) {
            load_ = job_.result();
            seen_ = job_.finished();
            rebuild(load_);
        }
        const history::HistoryLoad& load{load_};
        ImGui::BeginDisabled(busy);
        if (ImGui::Button(tr("Refresh").data())) {
            static_cast<void>(job_.refresh());
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (!load.done) {
            ImGui::TextDisabled("%s", tr("Reading the history...").data());
        } else {
            ImGui::TextWrapped("%s", totals_.c_str());
        }
        ImGui::TextDisabled("%s",
                            tr("This is your own history. Cleans that ran as root (a scheduled system clean, or an "
                               "engine started with pkexec) are recorded in /var/lib/housewerk, which the window "
                               "does not read.")
                                .data());
        if (load.done && !load.message.empty()) {
            if (load.ok) {
                ImGui::TextDisabled("%s", load.message.c_str());
            } else {
                ImGui::TextColored(ImVec4{1.0F, 0.45F, 0.45F, 1.0F}, "%s", load.message.c_str());
            }
        }
        ImGui::Separator();
        if (load.done && load.ok && rows_.empty()) {
            ImGui::TextUnformatted(tr("No history yet.").data());
        }
        draw_table(load);
    }

private:
    void rebuild(const history::HistoryLoad& load) {
        rows_ = history::make_rows(load.entries);
        totals_ = history::totals_line(history::compute_totals(load.entries, load.now));
        selected_ = rows_.size();
    }

    void draw_table(const history::HistoryLoad& load) {
        const float height{ImGui::GetContentRegionAvail().y * 0.6F};
        if (ImGui::BeginTable("history", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                              ImVec2{0.0F, height})) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn(tr("Time (UTC)").data());
            ImGui::TableSetupColumn(tr("Cleaned").data(), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(tr("Freed").data());
            ImGui::TableSetupColumn(tr("Notes").data());
            ImGui::TableHeadersRow();
            for (std::size_t index{0U}; index < rows_.size(); ++index) {
                const history::HistoryRow& row{rows_[index]};
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const std::string label{row.time + "##" + std::to_string(index)};
                if (ImGui::Selectable(label.c_str(), selected_ == index, ImGuiSelectableFlags_SpanAllColumns)) {
                    selected_ = index;
                }
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(row.what.c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(row.freed.c_str());
                ImGui::TableNextColumn();
                std::string notes{row.marks};
                if (row.errors > 0U) {
                    notes += (notes.empty() ? "" : ", ") + fill(tr("{0} errors"), {std::to_string(row.errors)});
                }
                ImGui::TextUnformatted(notes.c_str());
            }
            ImGui::EndTable();
        }
        if (selected_ < rows_.size()) {
            const history::HistoryRow& row{rows_[selected_]};
            ImGui::TextUnformatted(fill(tr("Clean of {0}"), {row.time}).c_str());
            for (const std::string& line : history::item_lines(load.entries[row.entry])) {
                ImGui::BulletText("%s", line.c_str());
            }
        }
    }

    history::HistoryJob job_;
    bool asked_{false};
    std::uint64_t seen_{0U};
    history::HistoryLoad load_;
    std::vector<history::HistoryRow> rows_;
    std::string totals_;
    std::size_t selected_{0U};
};

}  // namespace

takt::Status register_history_panels(GuiContext& context) noexcept {
    context.panels.push_back(std::make_unique<HistoryPanel>());
    return takt::Status::kOk;
}

}  // namespace house::gui
