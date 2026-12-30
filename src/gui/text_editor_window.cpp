#include "gui/text_editor_window.hpp"

#include <imgui.h>

#include <utility>

#include "core/text.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

const ImVec4 kErrorColour{1.0F, 0.45F, 0.45F, 1.0F};
const ImVec4 kNoteColour{0.65F, 0.65F, 0.65F, 1.0F};

/// Lets the ImGui text box grow the std::string it edits.
int grow_text(ImGuiInputTextCallbackData* const data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* const text{static_cast<std::string*>(data->UserData)};
        text->resize(static_cast<std::size_t>(data->BufTextLen));
        data->Buf = text->data();
    }
    return 0;
}

[[nodiscard]] std::string problem_of(const takt::Status status) {
    if (status == takt::Status::kNotFound) {
        return std::string{tr("its folder does not exist")};
    }
    if (status == takt::Status::kPermissionDenied) {
        return std::string{tr("it is a link or not a plain file, or this account may not read or write it")};
    }
    if (status == takt::Status::kResourceLimit) {
        return std::string{tr("it is larger than 4 MiB: edit it with `housewerk edit` in a terminal")};
    }
    return std::string{takt::to_string(status)};
}

}  // namespace

TextEditorWindow::~TextEditorWindow() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool TextEditorWindow::open(const std::string& path) {
    {
        const std::scoped_lock lock{mutex_};
        if (running_ != Task::kNone) {
            return false;
        }
    }
    if (shown_ && modified_) {
        ask_close_ = true;  // the unsaved text first
        return false;
    }
    path_ = path;
    text_.clear();
    loaded_ = false;
    modified_ = false;
    read_only_ = false;
    message_.clear();
    shown_ = true;
    start(Task::kReading, false);
    return true;
}

void TextEditorWindow::start(const Task task, const bool overwrite_changed) {
    {
        const std::scoped_lock lock{mutex_};
        running_ = task;
        finished_ = false;
    }
    // The previous task's thread has ended (running_ was kNone), so joining it does not wait.
    if (thread_.joinable()) {
        thread_.join();
    }
    thread_ = std::thread{
        [this, task, path = path_, text = (task == Task::kSaving) ? text_ : std::string{}, identity = identity_,
         overwrite_changed]() mutable { work(task, path, std::move(text), identity, overwrite_changed); }};
}

void TextEditorWindow::work(const Task task, const std::string& path, std::string text, platform::FileIdentity identity,
                            const bool overwrite_changed) {
    takt::Status status{takt::Status::kOk};
    platform::FileIdentity now{identity};
    if (task == Task::kReading) {
        Expected<platform::TextFile> read{platform::read_text_file(path, kMaxBytes)};
        status = read.has_value() ? takt::Status::kOk : read.status();
        if (read.has_value()) {
            platform::TextFile file{read.take()};
            text = std::move(file.content);
            now = file.identity;
        }
    } else {
        status = platform::save_text_file(path, text, identity, overwrite_changed);
        if (takt::is_ok(status)) {
            const Expected<platform::FileIdentity> saved{platform::text_file_identity(path)};
            now = saved.has_value() ? saved.value() : identity;
        }
        text.clear();
    }
    const std::scoped_lock lock{mutex_};
    finished_ = true;
    finished_task_ = task;
    result_ = status;
    result_text_ = std::move(text);
    result_identity_ = now;
    running_ = Task::kNone;
}

void TextEditorWindow::take_results() {
    Task task{Task::kNone};
    takt::Status status{takt::Status::kOk};
    std::string text{};
    platform::FileIdentity identity{};
    {
        const std::scoped_lock lock{mutex_};
        if (!finished_) {
            return;
        }
        finished_ = false;
        task = finished_task_;
        status = result_;
        text = std::move(result_text_);
        identity = result_identity_;
    }
    if (task == Task::kReading) {
        if (!takt::is_ok(status)) {
            message_ = fill(tr("{0} cannot be opened: {1}"), {path_, problem_of(status)});
            return;
        }
        text_ = std::move(text);
        identity_ = identity;
        loaded_ = true;
        if (text_.find('\0') != std::string::npos) {
            read_only_ = true;
            message_ = std::string{tr("A binary file (it holds NUL bytes): shown, not edited.")};
        } else if (!identity_.writable) {
            read_only_ = true;
            message_ = std::string{tr("This account may not write it: shown, not edited.")};
        } else if (!identity_.exists) {
            message_ = std::string{tr("A new file: saving makes it.")};
        } else {
            message_.clear();
        }
        return;
    }
    if (takt::is_ok(status)) {
        identity_ = identity;
        modified_ = false;
        message_ = fill(tr("Saved {0}."), {path_});
    } else if (status == takt::Status::kAlreadyExists) {
        ask_overwrite_ = true;
    } else {
        message_ = fill(tr("Not saved: {0}"), {problem_of(status)});
    }
}

void TextEditorWindow::draw() noexcept {
    if (!shown_) {
        return;
    }
    take_results();
    bool keep{true};
    const std::string title{fill(tr("Edit: {0}"), {path_}) + (modified_ ? " *" : "") + "###housewerk-editor"};
    ImGui::SetNextWindowSize(ImVec2{720.0F, 520.0F}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin(title.c_str(), &keep)) {
        bool running{false};
        {
            const std::scoped_lock lock{mutex_};
            running = running_ != Task::kNone;
        }
        if (!loaded_) {
            ImGui::TextUnformatted(running ? tr("Reading...").data() : "");
        } else {
            draw_buttons();
            ImGuiInputTextFlags flags{ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackResize};
            if (read_only_ || running) {
                flags |= ImGuiInputTextFlags_ReadOnly;
            }
            if (ImGui::InputTextMultiline("##text", text_.data(), text_.capacity() + 1U,
                                          ImVec2{-1.0F, -ImGui::GetTextLineHeightWithSpacing()}, flags, grow_text,
                                          &text_)) {
                modified_ = true;
            }
        }
        draw_message();
        draw_popups();
    }
    ImGui::End();
    if (!keep) {
        if (modified_) {
            ask_close_ = true;  // the popup decides; the window stays meanwhile
        } else {
            shown_ = false;
        }
    }
}

void TextEditorWindow::draw_message() const {
    if (message_.empty()) {
        return;
    }
    const bool error{(message_.rfind(std::string{tr("Not saved")}, 0U) == 0U) ||
                     (message_.find(std::string{tr("cannot be opened")}) != std::string::npos)};
    ImGui::PushStyleColor(ImGuiCol_Text, error ? kErrorColour : kNoteColour);
    ImGui::TextWrapped("%s", message_.c_str());
    ImGui::PopStyleColor();
}

void TextEditorWindow::draw_buttons() {
    bool running{false};
    {
        const std::scoped_lock lock{mutex_};
        running = running_ != Task::kNone;
    }
    ImGui::BeginDisabled(read_only_ || running || !modified_);
    if (ImGui::Button(tr("Save").data())) {
        start(Task::kSaving, false);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(running);
    if (ImGui::Button(tr("Reload from disk").data())) {
        modified_ = false;
        loaded_ = false;
        start(Task::kReading, false);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    std::string_view state{};
    if (read_only_) {
        state = tr("Read-only");
    } else if (modified_) {
        state = tr("Not saved");
    } else {
        // Saved: nothing to say.
    }
    ImGui::TextUnformatted(state.data(), state.data() + state.size());
}

void TextEditorWindow::draw_popups() {
    if (ask_overwrite_) {
        ImGui::OpenPopup("overwrite");
        ask_overwrite_ = false;
    }
    if (ImGui::BeginPopupModal("overwrite", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(tr("The file changed on disk since it was opened.").data());
        if (ImGui::Button(tr("Overwrite it with this text").data())) {
            start(Task::kSaving, true);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Cancel").data())) {
            message_ = std::string{tr("Not saved: the file on disk is as something else left it.")};
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (ask_close_) {
        ImGui::OpenPopup("unsaved");
        ask_close_ = false;
    }
    if (ImGui::BeginPopupModal("unsaved", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(fill(tr("{0} has changes that are not saved."), {path_}).c_str());
        if (ImGui::Button(tr("Close without saving").data())) {
            modified_ = false;
            shown_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Keep editing").data())) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

}  // namespace house::gui
