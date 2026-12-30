/// @file text_editor_window.hpp
/// @brief The window's text editor (docs/FEATURES.md, 9, item 13): a file opened from the Explorer panel, edited in a
///        window of its own and saved as the command line's editor saves (platform/text_file.hpp: no link followed,
///        a new file renamed over the old one, never over a file that changed on disk unless the person says so).
///        Reading and saving run on a thread of their own; draw() only draws and polls. The window never runs as root.

#ifndef HOUSE_GUI_TEXT_EDITOR_WINDOW_HPP
#define HOUSE_GUI_TEXT_EDITOR_WINDOW_HPP

#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "platform/text_file.hpp"
#include "takt/core/status.hpp"

namespace house::gui {

class TextEditorWindow final {
public:
    /// The largest file the window edits (an ImGui text box holds it whole).
    static constexpr std::size_t kMaxBytes{std::size_t{4U} << 20U};

    TextEditorWindow() noexcept = default;
    /// Waits for a running read or save.
    ~TextEditorWindow();
    TextEditorWindow(const TextEditorWindow&) = delete;
    TextEditorWindow& operator=(const TextEditorWindow&) = delete;
    TextEditorWindow(TextEditorWindow&&) = delete;
    TextEditorWindow& operator=(TextEditorWindow&&) = delete;

    /// Opens @p path (absolute): reads it on the worker thread. @return false while another file has unsaved changes
    /// (the window then asks about them first) or a read or save runs.
    [[nodiscard]] bool open(const std::string& path);
    /// Draws the editor's window when a file is open; call every frame.
    void draw() noexcept;
    [[nodiscard]] bool is_open() const noexcept {
        return shown_;
    }

private:
    enum class Task : std::uint8_t { kNone, kReading, kSaving };

    void start(Task task, bool overwrite_changed);
    void work(Task task, const std::string& path, std::string text, platform::FileIdentity identity,
              bool overwrite_changed);
    void take_results();
    void draw_message() const;
    void draw_buttons();
    void draw_popups();

    std::string path_;
    std::string text_;  ///< the text being edited (the ImGui box's buffer)
    platform::FileIdentity identity_{};
    bool shown_{false};
    bool loaded_{false};
    bool modified_{false};
    bool read_only_{false};
    std::string message_;
    bool ask_overwrite_{false};
    bool ask_close_{false};

    /// Shared with the worker thread.
    mutable std::mutex mutex_;
    Task running_{Task::kNone};
    bool finished_{false};
    Task finished_task_{Task::kNone};
    takt::Status result_{takt::Status::kOk};
    std::string result_text_;
    platform::FileIdentity result_identity_{};
    std::thread thread_;
};

}  // namespace house::gui

#endif  // HOUSE_GUI_TEXT_EDITOR_WINDOW_HPP
