/// @file editor.hpp
/// @brief Housewerk's own text editor (docs/FEATURES.md, 9, item 13), as a model: keys decoded from the terminal's
/// bytes
///        go in, the screen comes out as text. Nothing here touches a file or the terminal, so every behaviour is
///        tested with made-up keys; `edit` (editor_cli.cpp) and the TUI run it on a raw terminal, and do the file work
///        (platform/text_file.hpp) when it asks.
///
/// Keys, as nano's: arrows, Home, End, PgUp, PgDn; typing, Enter, Tab, Backspace, Delete; ^S save, ^Q quit (asks when
/// something is not saved), ^F find (Enter finds the next), ^N find the next again, ^G go to a line, ^Z undo.
/// Text is UTF-8 and kept byte for byte (a file in another encoding is shown with "?" and saved as it was where it was
/// not edited); its line ends (LF or CRLF) and whether it ends with one are kept. What the file holds is never sent to
/// the terminal as it is: control characters are shown as ^X and C1 characters and broken UTF-8 as "?", so a file
/// cannot drive the terminal.

#ifndef HOUSE_FEATURES_EDITOR_EDITOR_HPP
#define HOUSE_FEATURES_EDITOR_EDITOR_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "takt/core/status.hpp"

namespace house::editor {

/// The largest file the editor opens.
inline constexpr std::size_t kMaxFileBytes{std::size_t{16U} << 20U};

/// One key from the terminal.
struct Key final {
    enum class Kind : std::uint8_t {
        kNone,
        kText,  ///< text: one character, in UTF-8
        kEnter,
        kTab,
        kBackspace,
        kDelete,
        kLeft,
        kRight,
        kUp,
        kDown,
        kHome,
        kEnd,
        kPageUp,
        kPageDown,
        kEscape,
        kControl,  ///< control: 'a' to 'z' (Ctrl+S is 's')
    };
    Kind kind{Kind::kNone};
    std::string text;
    char control{0};
};

/// Takes the complete keys from the front of @p pending (the bytes read from the terminal so far) and leaves an
/// incomplete escape sequence or UTF-8 character there for the next read. With @p flush (no more bytes came for a
/// moment) what is left is decoded as it is: a lone ESC is the Escape key, an unfinished sequence is dropped.
[[nodiscard]] std::vector<Key> decode_keys(std::string& pending, bool flush);

/// What the editor asks the program that runs it to do after a key.
enum class Request : std::uint8_t {
    kNone,
    kSave,           ///< save content(); then call save_done()
    kSaveOverwrite,  ///< the same, over a file that changed on disk since it was opened (the person said so)
    kQuit,           ///< done: leave the editor
};

enum class Mode : std::uint8_t { kEdit, kFind, kGoto, kConfirmQuit, kConfirmRoot, kConfirmChanged };

struct EditorOptions final {
    bool read_only{false};
    std::string read_only_reason;   ///< why, for the message when a key would change the text
    bool confirm_root_save{false};  ///< ask once before the first save (a file root owns, as root)
    bool new_file{false};           ///< the file does not exist yet: the first save makes it
};

class Editor final {
public:
    Editor(std::string path, std::string_view content, EditorOptions options);

    /// Handles one key. @p page_rows: the rows of text the screen shows (PgUp and PgDn move by them).
    [[nodiscard]] Request handle(const Key& key, std::uint32_t page_rows);
    /// Says how the save asked for went: kOk (now saved; done when the person was quitting), kAlreadyExists (it changed
    /// on disk: the editor asks whether to overwrite), anything else (a message says it was not saved).
    void save_done(takt::Status status);
    /// A message for the status line (the program's own news: "Saved to ...").
    void tell(std::string message);

    /// The screen of @p rows by @p columns: a title line, the text, the status line and the keys' line, as terminal
    /// output (each line erased to its end, CR LF between lines as the raw terminal needs), the cursor placed last.
    /// Scrolls so the cursor is shown, hence not const.
    [[nodiscard]] std::string render(std::uint32_t rows, std::uint32_t columns);

    /// The text as it would be saved: the lines joined by the file's line end, with a last one if the file had one.
    [[nodiscard]] std::string content() const;
    [[nodiscard]] bool modified() const noexcept {
        return modified_;
    }
    [[nodiscard]] bool done() const noexcept {
        return done_;
    }
    [[nodiscard]] Mode mode() const noexcept {
        return mode_;
    }
    [[nodiscard]] std::size_t row() const noexcept {
        return row_;
    }
    [[nodiscard]] std::size_t column() const noexcept {
        return column_;
    }  ///< in bytes within the line
    [[nodiscard]] const std::vector<std::string>& lines() const noexcept {
        return lines_;
    }
    [[nodiscard]] const std::string& message() const noexcept {
        return message_;
    }
    [[nodiscard]] const std::string& path() const noexcept {
        return path_;
    }

private:
    struct Snapshot final {
        std::vector<std::string> lines;
        std::size_t row{0U};
        std::size_t column{0U};
    };
    enum class EditKind : std::uint8_t { kNone, kInsert, kDelete, kLine };

    [[nodiscard]] Request handle_edit(const Key& key, std::uint32_t page_rows);
    [[nodiscard]] Request handle_control(char control);
    [[nodiscard]] Request handle_prompt(const Key& key);
    [[nodiscard]] Request handle_confirm(const Key& key);
    [[nodiscard]] Request begin_save();
    [[nodiscard]] bool editable();
    void remember(EditKind kind);
    void undo();
    void insert_text(std::string_view text);
    void insert_newline();
    void backspace();
    void delete_forward();
    void move_horizontally(bool right);
    void move_vertically(std::int64_t rows);
    void find_next(bool from_next);
    void go_to_line();
    void clamp_column();
    [[nodiscard]] std::size_t display_column(std::size_t row, std::size_t byte) const;
    [[nodiscard]] std::size_t byte_at_display(std::size_t row, std::size_t display) const;
    [[nodiscard]] std::string status_line() const;
    [[nodiscard]] std::string keys_line() const;

    std::string path_;
    EditorOptions options_;
    std::vector<std::string> lines_;
    bool crlf_{false};
    bool final_newline_{true};
    std::size_t row_{0U};
    std::size_t column_{0U};
    std::size_t wanted_display_{0U};  ///< where up and down aim, as the person last placed the cursor
    std::size_t top_{0U};
    std::size_t left_{0U};
    bool modified_{false};
    bool done_{false};
    bool root_confirmed_{false};
    bool quit_after_save_{false};
    Mode mode_{Mode::kEdit};
    std::string input_;      ///< what is typed at a prompt
    std::string last_find_;  ///< what ^F last looked for
    std::string message_;
    std::vector<Snapshot> undo_;
    std::size_t undo_bytes_{0U};
    EditKind last_edit_{EditKind::kNone};
};

/// @return the line of @p text that a terminal shows, at most @p width columns from display column @p left: a tab as
///         spaces to the next multiple of 8, control characters as ^X, C1 characters and broken UTF-8 as "?".
[[nodiscard]] std::string visible_text(std::string_view text, std::size_t left, std::size_t width);

}  // namespace house::editor

#endif  // HOUSE_FEATURES_EDITOR_EDITOR_HPP
