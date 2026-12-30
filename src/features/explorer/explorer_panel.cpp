// The Explorer panel: scan a folder, see what fills it as a tree of sizes (docs/FEATURES.md, 4). The window's thread
// never touches a file: the exploration and the small jobs (catalog lookup, opening the file manager, excluding a
// path) run in an ExploreJob, whose answers this panel polls each frame. Nothing here deletes anything.

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/format.hpp"
#include "core/text.hpp"
#include "features/explorer/explorer.hpp"
#include "features/explorer/explorer_format.hpp"
#include "features/explorer/explorer_job.hpp"
#include "features/explorer/explorer_panel.hpp"
#include "gui/gui_context.hpp"
#include "gui/text_editor_window.hpp"
#include "platform/environment.hpp"
#include "platform/paths.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kPathCapacity{4096U};
/// The most rows one frame submits: the bound of the tree loop (a tree of open nodes, each with at most 61 rows).
constexpr std::size_t kMaxRowsPerFrame{std::size_t{1U} << 24U};

void text(const std::string& line) {
    ImGui::TextUnformatted(line.c_str());
}

/// "1 file" or "3 files": @p one and @p many are the two patterns, each with {0} for the number.
[[nodiscard]] std::string plural(const std::uint64_t count, const std::string_view one, const std::string_view many) {
    return fill((count == 1U) ? one : many, {std::to_string(count)});
}

[[nodiscard]] std::string percent(const std::uint64_t bytes, const std::uint64_t total) {
    std::array<char, 16U> buffer{};
    const double share{(total > 0U) ? ((100.0 * static_cast<double>(bytes)) / static_cast<double>(total)) : 0.0};
    const int written{std::snprintf(buffer.data(), buffer.size(), "%.1f%%", share)};
    return (written > 0) ? std::string{buffer.data()} : std::string{};
}

/// @return why an exploration ended without a result.
[[nodiscard]] std::string failure_text(const takt::Status status) {
    std::string text{takt::to_string(status)};
    if (status == takt::Status::kNotFound) {
        text = std::string{tr("it does not exist")};
    } else if (status == takt::Status::kInterrupted) {
        text = std::string{tr("stopped before anything was read")};
    } else {
        // the name of the status says it
    }
    return text;
}

/// What a row shows, whatever it stands for (a folder, a file, the "other" row or a reference row).
struct RowSpec final {
    const void* key{nullptr};  ///< identifies the row among its siblings, and the selection
    explorer::ExplorerRow row;
    std::string label;
    std::string note;  ///< reference rows: what they are
    bool leaf{true};
    bool open_by_default{false};
    bool show_files{false};
};

/// One open folder of the tree: its entries and how many were drawn.
struct Frame final {
    const explorer::ExplorerNode* node{nullptr};
    std::string path;
    std::vector<explorer::ExplorerEntry> entries;
    std::size_t shown{0U};
    std::size_t next{0U};
    bool other_done{false};
};

class ExplorerPanel final : public Panel {
public:
    explicit ExplorerPanel(SessionOpener opener) : job_{std::move(opener)} {
        const platform::Variables variables{platform::process_variables()};
        const auto home{variables.find("HOME")};
        set_path((home != variables.end() && !home->second.empty()) ? home->second : std::string{"/"});
    }

    [[nodiscard]] std::string_view title() const noexcept override {
        return "Explorer";
    }

    [[nodiscard]] std::string_view label() const noexcept override {
        return tr("Explorer");
    }

    void draw() noexcept override {
        poll();
        editor_.draw();
        draw_toolbar();
        draw_summary();
        const float details_height{ImGui::GetTextLineHeightWithSpacing() * 7.0F};
        if (ImGui::BeginChild("explorer tree", ImVec2{0.0F, -details_height}, ImGuiChildFlags_None)) {
            if (result_ != nullptr) {
                draw_table();
            } else if (!job_.running()) {
                ImGui::TextDisabled("%s",
                                    tr("Choose a folder and press Explore: nothing is read until you do.").data());
            } else {
                // The toolbar says what is being read.
            }
        }
        ImGui::EndChild();
        draw_details();
        draw_exclude_popup();
    }

private:
    void set_path(const std::string& path) {
        path_.fill('\0');
        path.copy(path_.data(), path_.size() - 1U);
    }

    /// Takes what the worker threads finished since the last frame.
    void poll() {
        explorer::FinishedExploration finished{};
        if (job_.take_finished(finished)) {
            selection_ = Selection{};
            matches_ = explorer::PathMatches{};
            requested_.clear();
            if (takt::is_ok(finished.status)) {
                result_ = std::move(finished.result);
                result_path_ = finished.path;
                error_.clear();
            } else {
                result_.reset();
                error_ = fill(tr("Cannot explore {0}: {1}"), {finished.path, failure_text(finished.status)});
            }
        }
        explorer::PathMatches matches{};
        if (job_.take_matches(matches)) {
            matches_ = std::move(matches);
        }
        explorer::JobNote note{};
        while (job_.take_note(note)) {
            note_ = note;
        }
    }

    void start_exploring() {
        const Expected<std::string> normalized{platform::normalize_path(path_.data())};
        const std::string_view given{path_.data()};
        if (given.empty() || (given.front() != '/') || !normalized.has_value()) {
            error_ = std::string{tr("Type an absolute path, such as /home or /var.")};
            return;
        }
        set_path(normalized.value());
        error_.clear();
        if (!job_.start(normalized.value())) {
            error_ = std::string{tr("An exploration is running: stop it first.")};
        }
    }

    void draw_toolbar() {
        const bool busy{job_.running()};
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 28.0F);
        ImGui::BeginDisabled(busy);
        bool entered{ImGui::InputText("##path", path_.data(), path_.size(), ImGuiInputTextFlags_EnterReturnsTrue)};
        ImGui::SameLine();
        if (ImGui::Button("/")) {
            set_path("/");
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "%s", tr("The whole file system (folders on other file systems are listed, not counted)").data());
        }
        ImGui::SameLine();
        entered = ImGui::Button(tr("Explore").data()) || entered;
        ImGui::EndDisabled();
        if (entered && !busy) {
            start_exploring();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!busy);
        if (ImGui::Button(tr("Stop").data())) {
            job_.cancel();
        }
        ImGui::EndDisabled();
        if (busy) {
            ImGui::SameLine();
            text(fill(tr("Reading {0}"), {job_.current_folder()}));
        }
        if (!error_.empty()) {
            ImGui::TextColored(ImVec4{1.0F, 0.45F, 0.45F, 1.0F}, "%s", error_.c_str());
        }
        if (!note_.text.empty()) {
            if (note_.failure) {
                ImGui::TextColored(ImVec4{1.0F, 0.45F, 0.45F, 1.0F}, "%s", note_.text.c_str());
            } else {
                ImGui::TextDisabled("%s", note_.text.c_str());
            }
        }
    }

    void draw_summary() const {
        if (result_ == nullptr) {
            return;
        }
        const explorer::ExploreResult& result{*result_};
        std::string line{
            fill(tr("{0} in {1} and {2} in {3}."),
                 {core::format_bytes(result.root.bytes), plural(result.root.files, tr("{0} file"), tr("{0} files")),
                  plural(result.root.folders, tr("{0} folder"), tr("{0} folders")), result_path_})};
        if (result.errors > 0U) {
            line += " " + fill(tr("{0} could not be read: sizes are at least these."),
                               {plural(result.errors, tr("{0} entry"), tr("{0} entries"))});
        }
        if (result.cancelled) {
            line += " ";
            line += tr("Stopped early: the sizes are incomplete.");
        }
        text(line);
    }

    // ---- the table

    void draw_table() {
        constexpr int kColumns{4};
        const ImGuiTableFlags flags{ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                                    ImGuiTableFlags_BordersInnerV};
        if (!ImGui::BeginTable("explorer", kColumns, flags)) {
            return;
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        const float font{ImGui::GetFontSize()};
        ImGui::TableSetupColumn(tr("Name").data(), ImGuiTableColumnFlags_WidthStretch, 4.0F);
        ImGui::TableSetupColumn(tr("Size").data(), ImGuiTableColumnFlags_WidthFixed, font * 7.0F);
        ImGui::TableSetupColumn(tr("Share of the root").data(), ImGuiTableColumnFlags_WidthFixed, font * 11.0F);
        ImGui::TableSetupColumn(tr("Files").data(), ImGuiTableColumnFlags_WidthFixed, font * 8.0F);
        ImGui::TableHeadersRow();
        draw_tree(*result_);
        draw_references(*result_);
        ImGui::EndTable();
    }

    [[nodiscard]] static Frame open_frame(const explorer::ExplorerNode& node, std::string path) {
        Frame frame{};
        frame.node = &node;
        frame.path = std::move(path);
        frame.entries = explorer::entries_of_node(node);
        frame.shown = std::min(frame.entries.size(), std::size_t{explorer::kMaxTop});
        return frame;
    }

    [[nodiscard]] static RowSpec folder_spec(const explorer::ExplorerNode& node, const std::string& name,
                                             const std::string& path) {
        RowSpec spec{};
        spec.key = &node;
        spec.row.kind = explorer::RowKind::kFolder;
        spec.row.name = name;
        spec.row.path = path;
        spec.row.bytes = node.bytes;
        spec.row.files = node.files;
        spec.row.folders = node.folders;
        spec.row.unreadable = node.unreadable;
        spec.row.cut = node.cut;
        spec.row.node = &node;
        spec.label = name + ((path == name) ? "" : "/");
        if (node.unreadable) {
            spec.label += tr("  (cannot be read)");
        } else if (node.cut) {
            spec.label += tr("  (too deep, not entered)");
        } else {
            // nothing more to say
        }
        const bool has_content{!node.children.empty() || !node.large_files.empty() || (node.other_folder_count > 0U) ||
                               (node.other_file_count > 0U)};
        spec.leaf = node.unreadable || node.cut || !has_content;
        spec.show_files = true;
        return spec;
    }

    /// Draws the tree of the open folders. Every open folder is a Frame on an explicit stack; no recursion.
    void draw_tree(const explorer::ExploreResult& result) {
        std::vector<Frame> stack{};
        const std::string& root_path{result.root.name};
        RowSpec root{folder_spec(result.root, root_path, root_path)};
        root.open_by_default = true;
        if (draw_row(root, root_path, result.root.bytes)) {
            stack.push_back(open_frame(result.root, root_path));
        }
        for (std::size_t rows{0U}; !stack.empty() && (rows < kMaxRowsPerFrame); ++rows) {
            Frame& frame{stack.back()};
            if (frame.next < frame.shown) {
                const explorer::ExplorerEntry entry{frame.entries[frame.next]};
                ++frame.next;
                draw_entry(entry, stack, result.root.bytes);
            } else if (!frame.other_done) {
                frame.other_done = true;
                explorer::ExplorerRow other{};
                if (explorer::other_entries_row(*frame.node, frame.entries, frame.shown, 0U, frame.path, other)) {
                    RowSpec spec{};
                    spec.key = nullptr;
                    spec.row = std::move(other);
                    spec.label = spec.row.name;
                    spec.show_files = false;
                    static_cast<void>(draw_row(spec, frame.path, result.root.bytes));
                }
            } else {
                stack.pop_back();
                ImGui::TreePop();
            }
        }
        // Folders left open by the row bound are closed so that ImGui's tree stack stays balanced.
        for (std::size_t left{0U}; left < stack.size(); ++left) {
            ImGui::TreePop();
        }
    }

    /// Draws one entry of the folder on top of @p stack; pushes the folder when it is open.
    void draw_entry(const explorer::ExplorerEntry& entry, std::vector<Frame>& stack, const std::uint64_t total) {
        const std::string parent{stack.back().path};
        if (entry.folder != nullptr) {
            const std::string path{platform::join_path(parent, entry.folder->name)};
            const RowSpec spec{folder_spec(*entry.folder, entry.folder->name, path)};
            if (draw_row(spec, parent, total)) {
                stack.push_back(open_frame(*entry.folder, path));
            }
        } else {
            RowSpec spec{};
            spec.key = entry.file;
            spec.row.kind = explorer::RowKind::kFile;
            spec.row.name = entry.file->name;
            spec.row.bytes = entry.file->bytes;
            spec.label = entry.file->name;
            static_cast<void>(draw_row(spec, parent, total));
        }
    }

    /// Draws one row. @p parent is the path of the folder it is in (a folder's own path for the "other" row; the row's
    /// path is made from it only when it is clicked or its menu opens).
    /// @return true when the row is a folder shown open: its entries follow, then a TreePop.
    [[nodiscard]] bool draw_row(const RowSpec& spec, const std::string& parent, const std::uint64_t total) {
        ImGui::TableNextRow();
        static_cast<void>(ImGui::TableNextColumn());
        const bool selected{(spec.key != nullptr) && (spec.key == selection_.key)};
        const bool other_selected{(spec.key == nullptr) && (selection_.key == nullptr) && selection_.valid &&
                                  (selection_.row.kind == explorer::RowKind::kOther) &&
                                  (selection_.row.path == parent)};
        ImGuiTreeNodeFlags flags{ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_OpenOnArrow |
                                 ImGuiTreeNodeFlags_OpenOnDoubleClick};
        if (spec.leaf) {
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        }
        if (spec.open_by_default) {
            flags |= ImGuiTreeNodeFlags_DefaultOpen;
        }
        if (selected || other_selected) {
            flags |= ImGuiTreeNodeFlags_Selected;
        }
        bool open{false};
        if (spec.key != nullptr) {
            open = ImGui::TreeNodeEx(spec.key, flags, "%s", spec.label.c_str());
        } else {
            // The "other" row has no object of its own: its text is its identity among its siblings.
            open = ImGui::TreeNodeEx("other rows", flags, "%s", spec.label.c_str());
        }
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            select(spec, parent);
        }
        draw_row_menu(spec, parent);
        static_cast<void>(ImGui::TableNextColumn());
        text(core::format_bytes(spec.row.bytes));
        static_cast<void>(ImGui::TableNextColumn());
        if (total > 0U) {
            const float fraction{static_cast<float>(static_cast<double>(spec.row.bytes) / static_cast<double>(total))};
            const std::string overlay{percent(spec.row.bytes, total)};
            ImGui::ProgressBar(fraction, ImVec2{-FLT_MIN, ImGui::GetTextLineHeight()}, overlay.c_str());
        }
        static_cast<void>(ImGui::TableNextColumn());
        if (spec.show_files && (spec.row.kind == explorer::RowKind::kFolder)) {
            text(std::to_string(spec.row.files));
        } else if (spec.row.kind == explorer::RowKind::kOther) {
            text(std::to_string(spec.row.other_files));
        } else {
            // a file: nothing in this column
        }
        return open && !spec.leaf;
    }

    [[nodiscard]] static std::string row_path(const RowSpec& spec, const std::string& parent) {
        std::string path{};
        if (!spec.row.path.empty()) {
            path = spec.row.path;
        } else if (spec.row.kind == explorer::RowKind::kOther) {
            path = parent;
        } else {
            path = platform::join_path(parent, spec.row.name);
        }
        return path;
    }

    void select(const RowSpec& spec, const std::string& parent) {
        selection_.valid = true;
        selection_.key = spec.key;
        selection_.row = spec.row;
        selection_.row.path = row_path(spec, parent);
        selection_.note = spec.note;
        if ((spec.row.kind != explorer::RowKind::kOther) && (requested_ != selection_.row.path)) {
            requested_ = selection_.row.path;
            job_.request_matches(requested_);
        }
    }

    void draw_row_menu(const RowSpec& spec, const std::string& parent) {
        if (!ImGui::BeginPopupContextItem()) {
            return;
        }
        select(spec, parent);
        const std::string path{selection_.row.path};
        if (ImGui::MenuItem(tr("Copy path").data())) {
            ImGui::SetClipboardText(path.c_str());
        }
        if (ImGui::MenuItem(tr("Open in the file manager").data())) {
            job_.open_folder(path);
        }
        if ((spec.row.kind == explorer::RowKind::kFile) && ImGui::MenuItem(tr("Edit...").data())) {
            static_cast<void>(editor_.open(path));  // busy or unsaved: the editor window says so
        }
        ImGui::BeginDisabled(spec.row.kind == explorer::RowKind::kOther);
        if (ImGui::MenuItem(tr("Exclude from cleaning...").data())) {
            exclude_path_ = path;
            open_exclude_popup_ = true;
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    void draw_references(const explorer::ExploreResult& result) {
        if (result.references.empty()) {
            return;
        }
        ImGui::TableNextRow();
        static_cast<void>(ImGui::TableNextColumn());
        ImGui::TextDisabled("%s", tr("For information").data());
        for (const explorer::Reference& reference : result.references) {
            RowSpec spec{};
            spec.key = &reference;
            spec.row.kind = explorer::RowKind::kFolder;
            spec.row.name = reference.path;
            spec.row.path = reference.path;
            spec.row.bytes = reference.bytes;
            if (reference.kind == explorer::ReferenceKind::kMountPoint) {
                spec.note = std::string{tr("Another file system is mounted here: it is not entered and not counted.")};
                spec.label = reference.path + std::string{tr("  (another file system, not counted)")};
            } else {
                spec.note = std::string{
                    tr("A swap file in use by the system: its space is counted. Turn swap off before removing it.")};
                spec.label = reference.path + std::string{tr("  (swap file in use)")};
            }
            static_cast<void>(draw_row(spec, reference.path, 0U));
        }
    }

    // ---- details

    void draw_details() {
        ImGui::Separator();
        if (!selection_.valid) {
            ImGui::TextDisabled("%s", tr("Select a row to see its path and the catalog items that clean it.").data());
            return;
        }
        const explorer::ExplorerRow& row{selection_.row};
        const std::uint64_t total{(result_ != nullptr) ? result_->root.bytes : 0U};
        text(row.path);
        std::string line{core::format_bytes(row.bytes)};
        if (total > 0U) {
            line += fill(tr(" ({0} of {1})"), {percent(row.bytes, total), core::format_bytes(total)});
        }
        if (row.kind == explorer::RowKind::kFolder) {
            line += fill(tr(", {0} and {1} below"), {plural(row.files, tr("{0} file"), tr("{0} files")),
                                                     plural(row.folders, tr("{0} folder"), tr("{0} folders"))});
        } else if (row.kind == explorer::RowKind::kOther) {
            line = fill(tr("{0} in this folder, together {1}: each too small to be listed"), {row.name, line});
        } else {
            // a file: its size is all there is
        }
        text(line);
        if (!selection_.note.empty()) {
            ImGui::TextDisabled("%s", selection_.note.c_str());
        }
        if (row.unreadable) {
            ImGui::TextDisabled("%s", tr("This folder could not be read: its size is unknown.").data());
        }
        if (ImGui::BeginChild("explorer matches", ImVec2{0.0F, 0.0F}, ImGuiChildFlags_None)) {
            draw_matches(row);
        }
        ImGui::EndChild();
    }

    void draw_matches(const explorer::ExplorerRow& row) {
        if (row.kind == explorer::RowKind::kOther) {
            return;
        }
        if (matches_.path != row.path) {
            ImGui::TextDisabled("%s", tr("Looking up the catalog items that cover this...").data());
        } else if (!matches_.error.empty()) {
            ImGui::TextDisabled("%s", fill(tr("The catalog is not available: {0}"), {matches_.error}).c_str());
        } else if (matches_.matches.empty()) {
            ImGui::TextDisabled("%s", tr("No catalog item covers this or lies inside it.").data());
        } else {
            for (const explorer::CatalogMatch& match : matches_.matches) {
                text(fill((match.relation == explorer::Relation::kCovers) ? tr("Covered by the item {0} ({1})")
                                                                          : tr("Holds the item {0} ({1})"),
                          {match.item_name, match.item_id}));
            }
        }
    }

    void draw_exclude_popup() {
        const std::string popup{with_id(tr("Exclude from cleaning"), "exclude_popup")};
        if (open_exclude_popup_) {
            ImGui::OpenPopup(popup.c_str());
            open_exclude_popup_ = false;
        }
        if (!ImGui::BeginPopupModal(popup.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        text(fill(tr("Keep {0} and everything below it out of every clean?"), {exclude_path_}));
        ImGui::TextDisabled("%s",
                            tr("The path is added to your exclusions file (the same as `housewerk exclusions add`). "
                               "The change applies when the engine next reads the file: restart Housewerk.")
                                .data());
        if (ImGui::Button(tr("Exclude").data())) {
            job_.exclude_path(exclude_path_);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Cancel").data())) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /// The selected row, kept as a copy: the result it came from may be replaced.
    struct Selection final {
        bool valid{false};
        const void* key{nullptr};
        explorer::ExplorerRow row;
        std::string note;
    };

    explorer::ExploreJob job_;
    TextEditorWindow editor_;  ///< a file opened with Edit..., in a window of its own
    std::array<char, kPathCapacity> path_{};
    std::shared_ptr<const explorer::ExploreResult> result_;
    std::string result_path_;
    std::string error_;
    explorer::JobNote note_;
    Selection selection_;
    std::string requested_;  ///< the path whose catalog items were asked for last
    explorer::PathMatches matches_;
    std::string exclude_path_;
    bool open_exclude_popup_{false};
};

}  // namespace

takt::Status register_explorer_panels(GuiContext& context) noexcept {
    context.panels.push_back(std::make_unique<ExplorerPanel>(context.open_session));
    return takt::Status::kOk;
}

}  // namespace house::gui
