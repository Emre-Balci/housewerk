#include "features/editor/editor.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "core/text.hpp"
#include "takt/protocol/text.hpp"

namespace house::editor {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kTabWidth{8U};
/// The undo history keeps snapshots of the whole text: at most this many bytes of them, and this many.
constexpr std::size_t kMaxUndoBytes{std::size_t{32U} << 20U};
constexpr std::size_t kMaxUndoSteps{200U};
/// The longest escape sequence read from a terminal; a longer one is dropped.
constexpr std::size_t kMaxEscapeBytes{16U};
constexpr unsigned char kEscape{0x1BU};
constexpr unsigned char kDeleteByte{0x7FU};
constexpr unsigned char kBackspaceByte{0x08U};
constexpr unsigned char kFirstC1Second{0x80U};
constexpr unsigned char kLastC1Second{0x9FU};
/// The screen's lines that are not text: the title, the status and the keys.
constexpr std::uint32_t kChromeRows{3U};
constexpr std::uint32_t kMinRows{4U};
constexpr std::uint32_t kMinColumns{10U};

[[nodiscard]] unsigned char byte_at(const std::string_view text, const std::size_t index) noexcept {
    return static_cast<unsigned char>(text[index]);
}

[[nodiscard]] bool is_continuation(const unsigned char byte) noexcept {
    return (byte & 0xC0U) == 0x80U;
}

/// The length a UTF-8 lead byte announces; 1 for anything that cannot lead a character.
[[nodiscard]] std::size_t utf8_length(const unsigned char lead) noexcept {
    if (lead < 0x80U) {
        return 1U;
    }
    if ((lead >= 0xC2U) && (lead <= 0xDFU)) {
        return 2U;
    }
    if ((lead >= 0xE0U) && (lead <= 0xEFU)) {
        return 3U;
    }
    return ((lead >= 0xF0U) && (lead <= 0xF4U)) ? 4U : 1U;
}

/// One character as a terminal shows it: its cells (each a string written to one column) and how many bytes it takes.
struct Glyph final {
    std::vector<std::string> cells;
    std::size_t bytes{1U};
};

[[nodiscard]] Glyph glyph_at(const std::string_view text, const std::size_t index, const std::size_t column) {
    Glyph glyph{};
    const unsigned char lead{byte_at(text, index)};
    if (lead == '\t') {
        glyph.cells.assign(kTabWidth - (column % kTabWidth), std::string{" "});
        return glyph;
    }
    if ((lead < 0x20U) || (lead == kDeleteByte)) {
        // A control character is shown, never sent: a file must not be able to drive the terminal.
        const char shown{(lead == kDeleteByte) ? '?' : static_cast<char>(lead + 0x40U)};
        glyph.cells = {std::string{"^"}, std::string(1U, shown)};
        return glyph;
    }
    if (lead < 0x80U) {
        glyph.cells = {std::string(1U, static_cast<char>(lead))};
        return glyph;
    }
    const std::size_t length{utf8_length(lead)};
    bool valid{(length > 1U) && ((index + length) <= text.size())};
    for (std::size_t offset{1U}; valid && (offset < length); ++offset) {
        valid = is_continuation(byte_at(text, index + offset));
    }
    const bool c1{valid && (lead == 0xC2U) && (byte_at(text, index + 1U) >= kFirstC1Second) &&
                  (byte_at(text, index + 1U) <= kLastC1Second)};
    if (!valid || c1) {
        glyph.cells = {std::string{"?"}};
        glyph.bytes = valid ? length : 1U;
        return glyph;
    }
    glyph.cells = {std::string{text.substr(index, length)}};
    glyph.bytes = length;
    return glyph;
}

[[nodiscard]] std::size_t next_boundary(const std::string& line, const std::size_t byte) noexcept {
    std::size_t next{byte + 1U};
    while ((next < line.size()) && is_continuation(byte_at(line, next))) {
        ++next;
    }
    return std::min(next, line.size());
}

[[nodiscard]] std::size_t previous_boundary(const std::string& line, const std::size_t byte) noexcept {
    std::size_t previous{(byte > 0U) ? (byte - 1U) : 0U};
    while ((previous > 0U) && is_continuation(byte_at(line, previous))) {
        --previous;
    }
    return previous;
}

/// The columns @p text shows as (after visible_text(), so one byte that is not a continuation is one column).
[[nodiscard]] std::size_t shown_width(const std::string_view text) noexcept {
    return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](const char character) {
        return !is_continuation(static_cast<unsigned char>(character));
    }));
}

/// An escape sequence at @p at of @p pending: @return the bytes it takes (0: incomplete, wait for more), with @p key.
[[nodiscard]] std::size_t escape_key(const std::string& pending, const std::size_t at, const bool flush, Key& key) {
    if ((at + 1U) >= pending.size()) {
        if (flush) {
            key.kind = Key::Kind::kEscape;
            return 1U;
        }
        return 0U;
    }
    const char introducer{pending[at + 1U]};
    if ((introducer != '[') && (introducer != 'O')) {
        key.kind = Key::Kind::kEscape;  // Esc, then the next key on its own (Alt+key is not used)
        return 1U;
    }
    std::size_t end{at + 2U};
    while ((end < pending.size()) && ((end - at) < kMaxEscapeBytes) &&
           (((pending[end] >= '0') && (pending[end] <= '9')) || (pending[end] == ';'))) {
        ++end;
    }
    if (end >= pending.size()) {
        return flush ? (pending.size() - at) : 0U;  // unfinished: wait, or drop it
    }
    const char final_byte{pending[end]};
    const std::string_view parameters{std::string_view{pending}.substr(at + 2U, end - at - 2U)};
    const std::string_view first{parameters.substr(0U, parameters.find(';'))};
    switch (final_byte) {
        case 'A':
            key.kind = Key::Kind::kUp;
            break;
        case 'B':
            key.kind = Key::Kind::kDown;
            break;
        case 'C':
            key.kind = Key::Kind::kRight;
            break;
        case 'D':
            key.kind = Key::Kind::kLeft;
            break;
        case 'H':
            key.kind = Key::Kind::kHome;
            break;
        case 'F':
            key.kind = Key::Kind::kEnd;
            break;
        case '~':
            if ((first == "1") || (first == "7")) {
                key.kind = Key::Kind::kHome;
            } else if ((first == "4") || (first == "8")) {
                key.kind = Key::Kind::kEnd;
            } else if (first == "3") {
                key.kind = Key::Kind::kDelete;
            } else if (first == "5") {
                key.kind = Key::Kind::kPageUp;
            } else if (first == "6") {
                key.kind = Key::Kind::kPageDown;
            } else {
                key.kind = Key::Kind::kNone;  // Insert, F5...: not used
            }
            break;
        default:
            key.kind = Key::Kind::kNone;
            break;
    }
    return end - at + 1U;
}

/// A byte below 0x80 that is not ESC: @return its key.
[[nodiscard]] Key ascii_key(const unsigned char byte) {
    Key key{};
    if ((byte == '\r') || (byte == '\n')) {
        key.kind = Key::Kind::kEnter;
    } else if (byte == '\t') {
        key.kind = Key::Kind::kTab;
    } else if ((byte == kDeleteByte) || (byte == kBackspaceByte)) {
        key.kind = Key::Kind::kBackspace;
    } else if ((byte >= 0x01U) && (byte <= 0x1AU)) {
        key.kind = Key::Kind::kControl;
        key.control = static_cast<char>('a' + (byte - 1U));
    } else if (byte >= 0x20U) {
        key.kind = Key::Kind::kText;
        key.text = std::string(1U, static_cast<char>(byte));
    } else {
        key.kind = Key::Kind::kNone;  // NUL and the rarer control keys
    }
    return key;
}

}  // namespace

std::vector<Key> decode_keys(std::string& pending, const bool flush) {
    std::vector<Key> keys{};
    std::size_t at{0U};
    // Each pass takes at least one byte, or stops: the loop ends within pending.size() passes.
    for (std::size_t pass{0U}; (pass <= pending.size()) && (at < pending.size()); ++pass) {
        const unsigned char byte{byte_at(pending, at)};
        Key key{};
        std::size_t used{1U};
        if (byte == kEscape) {
            used = escape_key(pending, at, flush, key);
            if (used == 0U) {
                break;
            }
        } else if ((byte == '\r') && ((at + 1U) < pending.size()) && (pending[at + 1U] == '\n')) {
            key.kind = Key::Kind::kEnter;  // CR LF from a paste is one line end
            used = 2U;
        } else if (byte < 0x80U) {
            key = ascii_key(byte);
        } else {
            const std::size_t length{utf8_length(byte)};
            if (((at + length) > pending.size()) && !flush) {
                break;
            }
            used = std::min(length, pending.size() - at);
            key.kind = Key::Kind::kText;
            key.text = pending.substr(at, used);
        }
        if (key.kind != Key::Kind::kNone) {
            keys.push_back(std::move(key));
        }
        at += used;
    }
    pending.erase(0U, at);
    return keys;
}

std::string visible_text(const std::string_view text, const std::size_t left, const std::size_t width) {
    std::string shown{};
    std::size_t column{0U};
    std::size_t index{0U};
    for (std::size_t pass{0U}; (pass <= text.size()) && (index < text.size()) && (column < (left + width)); ++pass) {
        const Glyph glyph{glyph_at(text, index, column)};
        for (const std::string& cell : glyph.cells) {
            if ((column >= left) && (column < (left + width))) {
                shown += cell;
            }
            ++column;
        }
        index += glyph.bytes;
    }
    return shown;
}

Editor::Editor(std::string path, const std::string_view content, EditorOptions options)
    : path_{std::move(path)}, options_{std::move(options)} {
    const std::size_t newlines{static_cast<std::size_t>(std::count(content.begin(), content.end(), '\n'))};
    std::size_t crlfs{0U};
    for (std::size_t index{1U}; index < content.size(); ++index) {
        crlfs += ((content[index] == '\n') && (content[index - 1U] == '\r')) ? 1U : 0U;
    }
    crlf_ = (newlines > 0U) && (crlfs == newlines);
    final_newline_ = content.empty() || (content.back() == '\n');
    std::size_t start{0U};
    for (std::size_t pass{0U}; pass <= content.size(); ++pass) {
        const std::size_t end{std::min(content.find('\n', start), content.size())};
        std::string line{content.substr(start, end - start)};
        if (crlf_ && !line.empty() && (line.back() == '\r')) {
            line.pop_back();
        }
        lines_.push_back(std::move(line));
        if (end >= content.size()) {
            break;
        }
        start = end + 1U;
    }
    if (final_newline_ && (lines_.size() > 1U) && lines_.back().empty()) {
        lines_.pop_back();  // the line end at the end of the file, not an empty last line
    }
    if (lines_.empty()) {
        lines_.emplace_back();
    }
}

std::string Editor::content() const {
    if ((lines_.size() == 1U) && lines_.front().empty()) {
        return std::string{};
    }
    const std::string_view end{crlf_ ? "\r\n" : "\n"};
    std::string text{};
    for (std::size_t index{0U}; index < lines_.size(); ++index) {
        text += lines_[index];
        if (((index + 1U) < lines_.size()) || final_newline_) {
            text += end;
        }
    }
    return text;
}

void Editor::tell(std::string message) {
    message_ = std::move(message);
}

Request Editor::handle(const Key& key, const std::uint32_t page_rows) {
    if (mode_ == Mode::kEdit) {
        message_.clear();
        return handle_edit(key, page_rows);
    }
    if ((mode_ == Mode::kFind) || (mode_ == Mode::kGoto)) {
        return handle_prompt(key);
    }
    return handle_confirm(key);
}

bool Editor::editable() {
    if (options_.read_only) {
        message_ = fill(tr("Read-only: {0}"), {options_.read_only_reason});
        return false;
    }
    return true;
}

Request Editor::handle_edit(const Key& key, const std::uint32_t page_rows) {
    switch (key.kind) {
        case Key::Kind::kText:
            if (editable()) {
                remember(EditKind::kInsert);
                insert_text(key.text);
            }
            break;
        case Key::Kind::kTab:
            if (editable()) {
                remember(EditKind::kInsert);
                insert_text("\t");
            }
            break;
        case Key::Kind::kEnter:
            if (editable()) {
                remember(EditKind::kLine);
                insert_newline();
            }
            break;
        case Key::Kind::kBackspace:
            if (editable()) {
                remember(EditKind::kDelete);
                backspace();
            }
            break;
        case Key::Kind::kDelete:
            if (editable()) {
                remember(EditKind::kDelete);
                delete_forward();
            }
            break;
        case Key::Kind::kLeft:
        case Key::Kind::kRight:
            move_horizontally(key.kind == Key::Kind::kRight);
            break;
        case Key::Kind::kUp:
        case Key::Kind::kDown:
            move_vertically((key.kind == Key::Kind::kUp) ? -1 : 1);
            break;
        case Key::Kind::kPageUp:
        case Key::Kind::kPageDown: {
            const std::int64_t page{static_cast<std::int64_t>(std::max<std::uint32_t>(page_rows, 1U))};
            move_vertically((key.kind == Key::Kind::kPageUp) ? -page : page);
            break;
        }
        case Key::Kind::kHome:
        case Key::Kind::kEnd:
            column_ = (key.kind == Key::Kind::kHome) ? 0U : lines_[row_].size();
            wanted_display_ = display_column(row_, column_);
            last_edit_ = EditKind::kNone;
            break;
        case Key::Kind::kControl:
            return handle_control(key.control);
        case Key::Kind::kEscape:
        case Key::Kind::kNone:
            break;
    }
    return Request::kNone;
}

Request Editor::handle_control(const char control) {
    switch (control) {
        case 's':
            return begin_save();
        case 'q':
            if (!modified_) {
                done_ = true;
                return Request::kQuit;
            }
            mode_ = Mode::kConfirmQuit;
            break;
        case 'f':
            mode_ = Mode::kFind;
            input_ = last_find_;
            break;
        case 'n':
            if (last_find_.empty()) {
                message_ = std::string{tr("Nothing to find yet: ^F asks what to find.")};
            } else {
                find_next(true);
            }
            break;
        case 'g':
            mode_ = Mode::kGoto;
            input_.clear();
            break;
        case 'z':
            undo();
            break;
        default:
            message_ = std::string{tr("^Q quits, ^S saves, ^F finds, ^G goes to a line, ^Z undoes.")};
            break;
    }
    return Request::kNone;
}

Request Editor::handle_prompt(const Key& key) {
    if (key.kind == Key::Kind::kText) {
        input_ += key.text;
    } else if ((key.kind == Key::Kind::kBackspace) && !input_.empty()) {
        input_.erase(previous_boundary(input_, input_.size()));
    } else if ((key.kind == Key::Kind::kEscape) || ((key.kind == Key::Kind::kControl) && (key.control == 'c'))) {
        mode_ = Mode::kEdit;
    } else if (key.kind == Key::Kind::kEnter) {
        const Mode was{mode_};
        mode_ = Mode::kEdit;
        if (was == Mode::kFind) {
            last_find_ = input_;
            find_next(true);
        } else {
            go_to_line();
        }
    } else {
        // Other keys do nothing at a prompt.
    }
    return Request::kNone;
}

Request Editor::handle_confirm(const Key& key) {
    const bool text{key.kind == Key::Kind::kText};
    const bool yes{text && ((key.text == "y") || (key.text == "Y"))};
    const bool no{text && ((key.text == "n") || (key.text == "N"))};
    const bool cancel{(key.kind == Key::Kind::kEscape) || ((key.kind == Key::Kind::kControl) && (key.control == 'c'))};
    if (!yes && !no && !cancel) {
        return Request::kNone;
    }
    const Mode was{mode_};
    mode_ = Mode::kEdit;
    if (was == Mode::kConfirmQuit) {
        if (yes) {
            quit_after_save_ = true;
            return begin_save();
        }
        if (no) {
            done_ = true;
            return Request::kQuit;
        }
        message_ = std::string{tr("Still editing.")};
        return Request::kNone;
    }
    if (yes) {
        root_confirmed_ = root_confirmed_ || (was == Mode::kConfirmRoot);
        return (was == Mode::kConfirmChanged) ? Request::kSaveOverwrite : Request::kSave;
    }
    quit_after_save_ = false;
    message_ = (was == Mode::kConfirmChanged)
                   ? std::string{tr("Not saved: the file on disk is as something else left it.")}
                   : std::string{tr("Not saved.")};
    return Request::kNone;
}

Request Editor::begin_save() {
    if (options_.read_only) {
        message_ = fill(tr("Read-only: {0}"), {options_.read_only_reason});
        quit_after_save_ = false;
        return Request::kNone;
    }
    if (options_.confirm_root_save && !root_confirmed_) {
        mode_ = Mode::kConfirmRoot;
        return Request::kNone;
    }
    return Request::kSave;
}

void Editor::save_done(const takt::Status status) {
    if (status == takt::Status::kOk) {
        modified_ = false;
        options_.new_file = false;
        message_ = fill(tr("Saved {0}."), {path_});
        done_ = quit_after_save_;
        return;
    }
    if (status == takt::Status::kAlreadyExists) {
        mode_ = Mode::kConfirmChanged;
        return;
    }
    quit_after_save_ = false;
    message_ = (status == takt::Status::kPermissionDenied)
                   ? std::string{tr("Not saved: no right to write it there, or it is no longer a plain file.")}
                   : fill(tr("Not saved: {0}."), {std::string{takt::to_string(status)}});
}

void Editor::remember(const EditKind kind) {
    if ((kind == last_edit_) && (kind != EditKind::kLine)) {
        return;  // typing goes on: one undo step for the run
    }
    Snapshot snapshot{lines_, row_, column_};
    std::size_t bytes{0U};
    for (const std::string& line : snapshot.lines) {
        bytes += line.size() + 1U;
    }
    undo_.push_back(std::move(snapshot));
    undo_bytes_ += bytes;
    // The oldest steps go first; the newest always stays, even alone over the limit.
    while ((undo_.size() > 1U) && ((undo_bytes_ > kMaxUndoBytes) || (undo_.size() > kMaxUndoSteps))) {
        std::size_t dropped{0U};
        for (const std::string& line : undo_.front().lines) {
            dropped += line.size() + 1U;
        }
        undo_bytes_ -= std::min(dropped, undo_bytes_);
        undo_.erase(undo_.begin());
    }
    last_edit_ = kind;
}

void Editor::undo() {
    if (undo_.empty()) {
        message_ = std::string{tr("Nothing to undo.")};
        return;
    }
    Snapshot& snapshot{undo_.back()};
    for (const std::string& line : snapshot.lines) {
        undo_bytes_ -= std::min(line.size() + 1U, undo_bytes_);
    }
    lines_ = std::move(snapshot.lines);
    row_ = snapshot.row;
    column_ = snapshot.column;
    undo_.pop_back();
    clamp_column();
    wanted_display_ = display_column(row_, column_);
    modified_ = true;
    last_edit_ = EditKind::kNone;
    message_ = std::string{tr("Undone.")};
}

void Editor::insert_text(const std::string_view text) {
    lines_[row_].insert(column_, text);
    column_ += text.size();
    wanted_display_ = display_column(row_, column_);
    modified_ = true;
}

void Editor::insert_newline() {
    std::string rest{lines_[row_].substr(column_)};
    lines_[row_].erase(column_);
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(row_ + 1U), std::move(rest));
    ++row_;
    column_ = 0U;
    wanted_display_ = 0U;
    modified_ = true;
}

void Editor::backspace() {
    if (column_ > 0U) {
        const std::size_t previous{previous_boundary(lines_[row_], column_)};
        lines_[row_].erase(previous, column_ - previous);
        column_ = previous;
    } else if (row_ > 0U) {
        column_ = lines_[row_ - 1U].size();
        lines_[row_ - 1U] += lines_[row_];
        lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(row_));
        --row_;
    } else {
        return;
    }
    wanted_display_ = display_column(row_, column_);
    modified_ = true;
}

void Editor::delete_forward() {
    if (column_ < lines_[row_].size()) {
        const std::size_t next{next_boundary(lines_[row_], column_)};
        lines_[row_].erase(column_, next - column_);
    } else if ((row_ + 1U) < lines_.size()) {
        lines_[row_] += lines_[row_ + 1U];
        lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(row_ + 1U));
    } else {
        return;
    }
    modified_ = true;
}

void Editor::move_horizontally(const bool right) {
    if (right && (column_ < lines_[row_].size())) {
        column_ = next_boundary(lines_[row_], column_);
    } else if (right && ((row_ + 1U) < lines_.size())) {
        ++row_;
        column_ = 0U;
    } else if (!right && (column_ > 0U)) {
        column_ = previous_boundary(lines_[row_], column_);
    } else if (!right && (row_ > 0U)) {
        --row_;
        column_ = lines_[row_].size();
    } else {
        // At the start or the end of the text.
    }
    wanted_display_ = display_column(row_, column_);
    last_edit_ = EditKind::kNone;
}

void Editor::move_vertically(const std::int64_t rows) {
    const std::int64_t last{static_cast<std::int64_t>(lines_.size()) - 1};
    const std::int64_t target{std::clamp(static_cast<std::int64_t>(row_) + rows, std::int64_t{0}, last)};
    row_ = static_cast<std::size_t>(target);
    column_ = byte_at_display(row_, wanted_display_);
    last_edit_ = EditKind::kNone;
}

void Editor::find_next(const bool from_next) {
    if (last_find_.empty()) {
        return;
    }
    const std::size_t count{lines_.size()};
    // Every line once, from the cursor's, then the cursor's line again from its start (wrapping round).
    for (std::size_t step{0U}; step <= count; ++step) {
        const std::size_t row{(row_ + step) % count};
        const std::size_t from{(step == 0U) ? (column_ + (from_next ? 1U : 0U)) : 0U};
        const std::size_t found{(from <= lines_[row].size()) ? lines_[row].find(last_find_, from) : std::string::npos};
        if (found != std::string::npos) {
            if ((step > 0U) && (row <= row_)) {
                message_ = std::string{tr("Found again from the top.")};
            }
            row_ = row;
            column_ = found;
            wanted_display_ = display_column(row_, column_);
            return;
        }
    }
    message_ = fill(tr("Not found: {0}"), {last_find_});
}

void Editor::go_to_line() {
    const takt::Result<std::size_t> number{
        takt::parse_unsigned<std::size_t>(takt::Span<const char>{input_.data(), input_.size()})};
    if (!number.has_value() || (number.value() == 0U)) {
        message_ = fill(tr("Not a line number: {0}"), {input_});
        return;
    }
    row_ = std::min(number.value(), lines_.size()) - 1U;
    column_ = 0U;
    wanted_display_ = 0U;
    last_edit_ = EditKind::kNone;
}

void Editor::clamp_column() {
    row_ = std::min(row_, lines_.size() - 1U);
    column_ = std::min(column_, lines_[row_].size());
}

std::size_t Editor::display_column(const std::size_t row, const std::size_t byte) const {
    const std::string& line{lines_[row]};
    std::size_t column{0U};
    std::size_t index{0U};
    for (std::size_t pass{0U}; (pass <= line.size()) && (index < std::min(byte, line.size())); ++pass) {
        const Glyph glyph{glyph_at(line, index, column)};
        column += glyph.cells.size();
        index += glyph.bytes;
    }
    return column;
}

std::size_t Editor::byte_at_display(const std::size_t row, const std::size_t display) const {
    const std::string& line{lines_[row]};
    std::size_t column{0U};
    std::size_t index{0U};
    for (std::size_t pass{0U}; (pass <= line.size()) && (index < line.size()); ++pass) {
        const Glyph glyph{glyph_at(line, index, column)};
        if ((column + glyph.cells.size()) > display) {
            break;
        }
        column += glyph.cells.size();
        index += glyph.bytes;
    }
    return index;
}

std::string Editor::status_line() const {
    switch (mode_) {
        case Mode::kFind:
            return fill(tr("Find: {0}"), {input_});
        case Mode::kGoto:
            return fill(tr("Go to line: {0}"), {input_});
        case Mode::kConfirmQuit:
            return std::string{
                tr("Save the changes before quitting? y: save and quit, n: quit without saving, Esc: "
                   "keep editing")};
        case Mode::kConfirmRoot:
            return std::string{
                tr("This file belongs to root: a mistake in it can stop the system or a service. Save "
                   "it? (y/n)")};
        case Mode::kConfirmChanged:
            return std::string{tr("The file changed on disk since it was opened. Overwrite it with this text? (y/n)")};
        case Mode::kEdit:
            break;
    }
    if (!message_.empty()) {
        return message_;
    }
    std::string line{fill(tr("Line {0} of {1}, column {2}"), {std::to_string(row_ + 1U), std::to_string(lines_.size()),
                                                              std::to_string(display_column(row_, column_) + 1U)})};
    if (modified_) {
        line += "  " + std::string{tr("(modified)")};
    }
    return line;
}

std::string Editor::keys_line() const {
    if ((mode_ == Mode::kFind) || (mode_ == Mode::kGoto)) {
        return std::string{tr("Enter: go   Esc: cancel")};
    }
    if (mode_ != Mode::kEdit) {
        return std::string{tr("y: yes   n: no   Esc: cancel")};
    }
    return options_.read_only ? std::string{tr("^Q Quit   ^F Find   ^N Find next   ^G Go to line")}
                              : std::string{tr("^S Save   ^Q Quit   ^F Find   ^N Find next   ^G Go to line   ^Z "
                                               "Undo")};
}

std::string Editor::render(const std::uint32_t rows, const std::uint32_t columns) {
    std::string screen{"\x1b[?25l\x1b[H"};
    if ((rows < kMinRows) || (columns < kMinColumns)) {
        return screen + std::string{tr("Too small.")} + "\x1b[J";
    }
    const std::size_t text_rows{rows - kChromeRows};
    const std::size_t width{columns};
    clamp_column();
    if (row_ < top_) {
        top_ = row_;
    } else if (row_ >= (top_ + text_rows)) {
        top_ = row_ - text_rows + 1U;
    } else {
        // The cursor's line is on the screen.
    }
    const std::size_t cursor{display_column(row_, column_)};
    if (cursor < left_) {
        left_ = cursor;
    } else if (cursor >= (left_ + width)) {
        left_ = cursor - width + 1U;
    } else {
        // The cursor's column is on the screen.
    }
    std::string title{" " + fill(tr("Housewerk editor: {0}"), {path_})};
    if (options_.read_only) {
        title += "  " + std::string{tr("[read-only]")};
    } else if (options_.new_file) {
        title += "  " + std::string{tr("[new file]")};
    } else if (modified_) {
        title += "  " + std::string{tr("[modified]")};
    }
    const std::string shown_title{visible_text(title, 0U, width)};
    screen +=
        "\x1b[7m" + shown_title + std::string(width - std::min(width, shown_width(shown_title)), ' ') + "\x1b[0m\r\n";
    for (std::size_t index{0U}; index < text_rows; ++index) {
        const std::size_t line{top_ + index};
        screen += (line < lines_.size()) ? visible_text(lines_[line], left_, width) : std::string{"\x1b[2m~\x1b[0m"};
        screen += "\x1b[K\r\n";
    }
    const std::string status{visible_text(status_line(), 0U, width)};
    screen += status + "\x1b[K\r\n";
    screen += "\x1b[7m" + visible_text(keys_line(), 0U, width) + "\x1b[K\x1b[0m";
    std::size_t cursor_row{(row_ - top_) + 2U};
    std::size_t cursor_column{(cursor - left_) + 1U};
    if (mode_ != Mode::kEdit) {
        cursor_row = text_rows + 2U;
        cursor_column = std::min(shown_width(status) + 1U, width);
    }
    screen += "\x1b[" + std::to_string(cursor_row) + ";" + std::to_string(cursor_column) + "H\x1b[?25h";
    return screen;
}

}  // namespace house::editor
