// Housewerk's editor as a model: keys decoded from terminal bytes, editing, moving, finding, undoing, the questions
// before saving and quitting, line ends kept, and a screen that never passes a file's control characters on.

#include <string>
#include <vector>

#include "features/editor/editor.hpp"
#include "test_framework.hpp"

namespace editor = house::editor;
using editor::Key;

namespace {

constexpr std::uint32_t kPage{10U};

[[nodiscard]] Key text(const std::string& value) {
    Key key{};
    key.kind = Key::Kind::kText;
    key.text = value;
    return key;
}

[[nodiscard]] Key kind(const Key::Kind value) {
    Key key{};
    key.kind = value;
    return key;
}

[[nodiscard]] Key control(const char letter) {
    Key key{};
    key.kind = Key::Kind::kControl;
    key.control = letter;
    return key;
}

/// Types @p value one character at a time (ASCII).
void type(editor::Editor& edit, const std::string& value) {
    for (const char character : value) {
        static_cast<void>(edit.handle(text(std::string(1U, character)), kPage));
    }
}

[[nodiscard]] bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

}  // namespace

TEST_CASE(editor_decodes_keys_from_terminal_bytes) {
    std::string pending{"a\x1b[A\x1b[3~\x1bOH\r\x7f\x13\xc3\xa9\x1b[6~\x1b[1;5C"};
    const std::vector<Key> keys{editor::decode_keys(pending, false)};
    REQUIRE(keys.size() == 10U);
    CHECK(keys[0].kind == Key::Kind::kText);
    CHECK(keys[0].text == "a");
    CHECK(keys[1].kind == Key::Kind::kUp);
    CHECK(keys[2].kind == Key::Kind::kDelete);
    CHECK(keys[3].kind == Key::Kind::kHome);
    CHECK(keys[4].kind == Key::Kind::kEnter);
    CHECK(keys[5].kind == Key::Kind::kBackspace);
    CHECK(keys[6].kind == Key::Kind::kControl);
    CHECK(keys[6].control == 's');
    CHECK(keys[7].text == "\xc3\xa9");  // é, both bytes together
    CHECK(keys[8].kind == Key::Kind::kPageDown);
    CHECK(keys[9].kind == Key::Kind::kRight);  // Ctrl+Right: the modifier is not used
    CHECK(pending.empty());

    // Incomplete sequences wait for the next read; a lone ESC is the Escape key only once no more bytes came.
    std::string partial{"\x1b[5"};
    CHECK(editor::decode_keys(partial, false).empty());
    CHECK(partial == "\x1b[5");
    partial += "~";
    CHECK(editor::decode_keys(partial, false).front().kind == Key::Kind::kPageUp);
    std::string escape{"\x1b"};
    CHECK(editor::decode_keys(escape, false).empty());
    const std::vector<Key> flushed{editor::decode_keys(escape, true)};
    REQUIRE(flushed.size() == 1U);
    CHECK(flushed[0].kind == Key::Kind::kEscape);
    std::string half{"\xe2\x82"};  // the first two bytes of €
    CHECK(editor::decode_keys(half, false).empty());
    half += "\xac";
    CHECK(editor::decode_keys(half, false).front().text == "\xe2\x82\xac");
    std::string pasted{"x\r\ny"};
    CHECK(editor::decode_keys(pasted, false).size() == 3U);  // CR LF is one Enter
}

TEST_CASE(editor_keeps_line_ends_and_the_last_newline) {
    CHECK((editor::Editor{"/f", "a\nb\n", {}}.content() == "a\nb\n"));
    CHECK((editor::Editor{"/f", "a\nb", {}}.content() == "a\nb"));
    CHECK((editor::Editor{"/f", "a\r\nb\r\n", {}}.content() == "a\r\nb\r\n"));
    CHECK((editor::Editor{"/f", "", {}}.content().empty()));
    const editor::Editor mixed{"/f", "a\r\nb\n", {}};  // not every line end is CR LF: the CR stays in the text
    CHECK(mixed.lines().front() == "a\r");
    CHECK(mixed.content() == "a\r\nb\n");
    editor::Editor crlf{"/f", "one\r\ntwo\r\n", {}};
    static_cast<void>(crlf.handle(kind(Key::Kind::kEnd), kPage));
    static_cast<void>(crlf.handle(kind(Key::Kind::kEnter), kPage));
    type(crlf, "new");
    CHECK(crlf.content() == "one\r\nnew\r\ntwo\r\n");
}

TEST_CASE(editor_edits_and_moves_by_characters) {
    editor::Editor edit{"/f", "h\xc3\xa9llo\nworld\n", {}};
    CHECK(!edit.modified());
    static_cast<void>(edit.handle(kind(Key::Kind::kRight), kPage));
    static_cast<void>(edit.handle(kind(Key::Kind::kRight), kPage));
    CHECK(edit.column() == 3U);  // past "h" and both bytes of "é"
    static_cast<void>(edit.handle(kind(Key::Kind::kBackspace), kPage));
    CHECK(edit.lines()[0] == "hllo");
    static_cast<void>(edit.handle(kind(Key::Kind::kEnd), kPage));
    static_cast<void>(edit.handle(kind(Key::Kind::kDelete), kPage));  // joins the next line
    CHECK(edit.lines().size() == 1U);
    CHECK(edit.lines()[0] == "hlloworld");
    static_cast<void>(edit.handle(kind(Key::Kind::kEnter), kPage));
    CHECK(edit.lines().size() == 2U);
    CHECK(edit.lines()[0] == "hllo");
    CHECK(edit.lines()[1] == "world");
    static_cast<void>(edit.handle(kind(Key::Kind::kTab), kPage));
    CHECK(edit.lines()[1] == "\tworld");
    static_cast<void>(edit.handle(kind(Key::Kind::kUp), kPage));
    CHECK(edit.row() == 0U);
    CHECK(edit.column() == 4U);  // the tab put the cursor at column 8; line 0 has only 4 characters
    CHECK(edit.modified());
}

TEST_CASE(editor_finds_goes_to_lines_and_undoes) {
    editor::Editor edit{"/f", "alpha\nbeta\ngamma\nbeta\n", {}};
    static_cast<void>(edit.handle(control('f'), kPage));
    CHECK(edit.mode() == editor::Mode::kFind);
    type(edit, "beta");
    static_cast<void>(edit.handle(kind(Key::Kind::kEnter), kPage));
    CHECK(edit.row() == 1U);
    static_cast<void>(edit.handle(control('n'), kPage));
    CHECK(edit.row() == 3U);
    static_cast<void>(edit.handle(control('n'), kPage));
    CHECK(edit.row() == 1U);  // round again from the top
    CHECK(contains(edit.message(), "from the top"));
    static_cast<void>(edit.handle(control('f'), kPage));
    type(edit, "zz");
    static_cast<void>(edit.handle(kind(Key::Kind::kEnter), kPage));
    CHECK(contains(edit.message(), "Not found"));

    static_cast<void>(edit.handle(control('g'), kPage));
    type(edit, "3");
    static_cast<void>(edit.handle(kind(Key::Kind::kEnter), kPage));
    CHECK(edit.row() == 2U);
    type(edit, "xyz");
    static_cast<void>(edit.handle(kind(Key::Kind::kEnter), kPage));
    CHECK(edit.lines()[2] == "xyz");
    static_cast<void>(edit.handle(control('z'), kPage));  // the line break
    CHECK(edit.lines()[2] == "xyzgamma");
    static_cast<void>(edit.handle(control('z'), kPage));  // the typing, as one step
    CHECK(edit.lines()[2] == "gamma");
    static_cast<void>(edit.handle(control('z'), kPage));
    CHECK(contains(edit.message(), "Nothing to undo"));
}

TEST_CASE(editor_saves_and_quits_only_as_the_person_says) {
    editor::Editor edit{"/f", "text\n", {}};
    CHECK(edit.handle(control('q'), kPage) == editor::Request::kQuit);  // nothing changed: quits at once
    CHECK(edit.done());

    editor::Editor changed{"/f", "text\n", {}};
    type(changed, "x");
    CHECK(changed.handle(control('q'), kPage) == editor::Request::kNone);
    CHECK(changed.mode() == editor::Mode::kConfirmQuit);
    static_cast<void>(changed.handle(kind(Key::Kind::kEscape), kPage));
    CHECK(!changed.done());
    static_cast<void>(changed.handle(control('q'), kPage));
    CHECK(changed.handle(text("y"), kPage) == editor::Request::kSave);
    CHECK(!changed.done());
    changed.save_done(takt::Status::kOk);
    CHECK(changed.done());  // saved, then quit as asked
    CHECK(!changed.modified());

    editor::Editor discard{"/f", "text\n", {}};
    type(discard, "x");
    static_cast<void>(discard.handle(control('q'), kPage));
    CHECK(discard.handle(text("n"), kPage) == editor::Request::kQuit);
    CHECK(discard.modified());

    // The file changed on disk: the editor asks before overwriting it.
    editor::Editor racing{"/f", "text\n", {}};
    type(racing, "x");
    CHECK(racing.handle(control('s'), kPage) == editor::Request::kSave);
    racing.save_done(takt::Status::kAlreadyExists);
    CHECK(racing.mode() == editor::Mode::kConfirmChanged);
    CHECK(racing.handle(text("y"), kPage) == editor::Request::kSaveOverwrite);
    racing.save_done(takt::Status::kPermissionDenied);
    CHECK(contains(racing.message(), "Not saved"));
    CHECK(racing.modified());
}

TEST_CASE(editor_asks_once_before_saving_roots_file_and_never_saves_read_only) {
    editor::EditorOptions root{};
    root.confirm_root_save = true;
    editor::Editor system{"/etc/f", "a\n", root};
    type(system, "b");
    CHECK(system.handle(control('s'), kPage) == editor::Request::kNone);
    CHECK(system.mode() == editor::Mode::kConfirmRoot);
    CHECK(system.handle(text("n"), kPage) == editor::Request::kNone);
    CHECK(contains(system.message(), "Not saved"));
    static_cast<void>(system.handle(control('s'), kPage));
    CHECK(system.handle(text("y"), kPage) == editor::Request::kSave);
    system.save_done(takt::Status::kOk);
    type(system, "c");
    CHECK(system.handle(control('s'), kPage) == editor::Request::kSave);  // asked once per file

    editor::EditorOptions read_only{};
    read_only.read_only = true;
    read_only.read_only_reason = "a binary file";
    editor::Editor viewer{"/f", "a\n", read_only};
    type(viewer, "z");
    CHECK(viewer.lines()[0] == "a");
    CHECK(contains(viewer.message(), "a binary file"));
    CHECK(viewer.handle(control('s'), kPage) == editor::Request::kNone);
    CHECK(viewer.handle(control('q'), kPage) == editor::Request::kQuit);
}

TEST_CASE(editor_screen_never_passes_control_characters_on) {
    CHECK(editor::visible_text("a\tb", 0U, 20U) == "a       b");
    CHECK(editor::visible_text("x\x1b[31my", 0U, 20U) == "x^[[31my");  // ESC is shown, not sent
    CHECK(editor::visible_text("\x07\x7f", 0U, 20U) == "^G^?");
    CHECK(editor::visible_text("\xc2\x9b", 0U, 20U) == "?");  // C1 CSI
    CHECK(editor::visible_text("\xff", 0U, 20U) == "?");      // broken UTF-8
    CHECK(editor::visible_text("h\xc3\xa9llo", 1U, 3U) == "\xc3\xa9ll");
    editor::Editor edit{"/home/a/notes.txt", "one\n\x1b]0;owned\x07two\n", {}};
    const std::string screen{edit.render(10U, 40U)};
    CHECK(contains(screen, "notes.txt"));
    CHECK(contains(screen, "^[]0;owned^G"));
    CHECK(!contains(screen, "\x1b]0;"));
    CHECK(contains(screen, "^S Save"));
    CHECK(contains(edit.render(2U, 5U), "Too small"));
}
