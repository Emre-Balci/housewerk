#include "core/store/jsonc.hpp"

#include <sys/types.h>

#include <cstdint>
#include <utility>

#include "core/store/atomic_file.hpp"
#include "platform/fs_walk.hpp"

namespace house::core {

namespace {

/// The most objects and arrays inside one another that a settings file may hold.
constexpr std::size_t kMaxDepth{256U};

/// A cursor over JSONC text. Every function moves forward or reports the end, so loops over the text are bounded
/// by its length.
class Cursor final {
public:
    explicit Cursor(const std::string_view text) noexcept : text_{text} {}

    [[nodiscard]] std::size_t position() const noexcept {
        return position_;
    }
    [[nodiscard]] bool at_end() const noexcept {
        return position_ >= text_.size();
    }
    [[nodiscard]] char peek() const noexcept {
        return at_end() ? '\0' : text_[position_];
    }
    void advance() noexcept {
        if (!at_end()) {
            ++position_;
        }
    }

    /// Skips blanks and comments. @return false for an unterminated block comment.
    [[nodiscard]] bool skip_blank() noexcept {
        bool valid{true};
        while (valid && !at_end()) {
            const char character{text_[position_]};
            if ((character == ' ') || (character == '\t') || (character == '\n') || (character == '\r')) {
                ++position_;
            } else if ((character == '/') && (next() == '/')) {
                const std::size_t end{text_.find('\n', position_)};
                position_ = (end == std::string_view::npos) ? text_.size() : end;
            } else if ((character == '/') && (next() == '*')) {
                const std::size_t end{text_.find("*/", position_ + 2U)};
                valid = end != std::string_view::npos;
                position_ = valid ? (end + 2U) : text_.size();
            } else {
                break;
            }
        }
        return valid;
    }

    /// Reads a string at the cursor into @p raw (its bytes between the quotes, escapes as written).
    [[nodiscard]] bool read_string(std::string_view& raw) noexcept {
        bool valid{peek() == '"'};
        if (valid) {
            const std::size_t begin{position_ + 1U};
            std::size_t index{begin};
            while ((index < text_.size()) && (text_[index] != '"')) {
                index += (text_[index] == '\\') ? 2U : 1U;
            }
            valid = index < text_.size();
            raw = valid ? text_.substr(begin, index - begin) : std::string_view{};
            position_ = valid ? (index + 1U) : text_.size();
        }
        return valid;
    }

    /// Skips the value at the cursor (objects and arrays with what they hold). @return false when it is malformed.
    [[nodiscard]] bool skip_value() noexcept {
        std::size_t depth{0U};
        bool valid{true};
        // Each pass consumes at least one byte, or ends.
        do {
            valid = skip_blank() && !at_end();
            if (!valid) {
                break;
            }
            const char character{peek()};
            if (character == '"') {
                std::string_view ignored{};
                valid = read_string(ignored);
            } else if ((character == '{') || (character == '[')) {
                ++depth;
                ++position_;
                valid = depth <= kMaxDepth;
            } else if ((character == '}') || (character == ']')) {
                valid = depth > 0U;
                depth = valid ? (depth - 1U) : 0U;
                ++position_;
            } else if ((character == ',') || (character == ':')) {
                valid = depth > 0U;
                ++position_;
            } else {
                // A number, true, false or null: up to the next separator.
                const std::size_t start{position_};
                while (!at_end() && (std::string_view{",:{}[] \t\r\n/\""}.find(peek()) == std::string_view::npos)) {
                    ++position_;
                }
                valid = position_ > start;
            }
        } while (valid && (depth > 0U));
        return valid;
    }

private:
    [[nodiscard]] char next() const noexcept {
        return ((position_ + 1U) < text_.size()) ? text_[position_ + 1U] : '\0';
    }

    std::string_view text_;
    std::size_t position_{0U};
};

/// What the top-level object looks like: where the member is, where it closes, and how its last member ends.
struct ObjectShape final {
    JsoncMember member;
    std::size_t close{0U};  ///< the position of the closing brace
    bool has_members{false};
    std::size_t after_last{0U};  ///< one past the last member's value
    bool trailing_comma{false};  ///< a comma follows the last member
    std::size_t comma{0U};       ///< its position, when there is one
};

[[nodiscard]] takt::Status read_object(const std::string_view text, const std::string_view key, ObjectShape& shape) {
    Cursor cursor{text};
    if (!cursor.skip_blank() || (cursor.peek() != '{')) {
        return takt::Status::kInvalidArgument;
    }
    cursor.advance();
    bool valid{true};
    bool closed{false};
    // Each pass reads one member (or the closing brace), so it ends within the text's length.
    while (valid && !closed) {
        valid = cursor.skip_blank() && !cursor.at_end();
        if (!valid) {
            break;
        }
        if (cursor.peek() == '}') {
            shape.close = cursor.position();
            closed = true;
            break;
        }
        std::string_view name{};
        valid = cursor.read_string(name) && cursor.skip_blank() && (cursor.peek() == ':');
        if (!valid) {
            break;
        }
        cursor.advance();
        valid = cursor.skip_blank();
        const std::size_t begin{cursor.position()};
        valid = valid && cursor.skip_value();
        if (!valid) {
            break;
        }
        if (name == key) {
            shape.member.found = true;
            shape.member.value_begin = begin;
            shape.member.value_end = cursor.position();
        }
        shape.has_members = true;
        shape.after_last = cursor.position();
        shape.trailing_comma = false;
        valid = cursor.skip_blank();
        if (valid && (cursor.peek() == ',')) {
            shape.trailing_comma = true;
            shape.comma = cursor.position();
            cursor.advance();
        } else if (valid && (cursor.peek() != '}')) {
            valid = false;
        } else {
            // The closing brace comes next.
        }
    }
    return (valid && closed) ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

[[nodiscard]] bool is_blank(const std::string_view text) noexcept {
    return text.find_first_not_of(" \t\r\n") == std::string_view::npos;
}

}  // namespace

takt::Status find_jsonc_member(const std::string_view text, const std::string_view key, JsoncMember& member) {
    ObjectShape shape{};
    const takt::Status status{read_object(text, key, shape)};
    if (takt::is_ok(status)) {
        member = shape.member;
    }
    return status;
}

Expected<std::string> set_jsonc_member(const std::string_view text, const std::string_view key,
                                       const std::string_view value) {
    std::string quoted_key{"\""};
    quoted_key += key;
    quoted_key += '"';
    if (is_blank(text)) {
        return Expected<std::string>::success("{\n    " + quoted_key + ": " + std::string{value} + "\n}\n");
    }
    ObjectShape shape{};
    if (!takt::is_ok(read_object(text, key, shape))) {
        return Expected<std::string>::failure(takt::Status::kInvalidArgument);
    }
    std::string result{};
    if (shape.member.found) {
        result = std::string{text.substr(0U, shape.member.value_begin)};
        result += value;
        result += text.substr(shape.member.value_end);
    } else if (shape.has_members) {
        // After the last member: its comma (if it has none), a new line, and the member, indented like settings files.
        result = std::string{text.substr(0U, shape.after_last)};
        if (shape.trailing_comma) {
            result += text.substr(shape.after_last, (shape.comma + 1U) - shape.after_last);
            result += "\n    " + quoted_key + ": " + std::string{value};
            result += text.substr(shape.comma + 1U);
        } else {
            result += ",\n    " + quoted_key + ": " + std::string{value};
            result += text.substr(shape.after_last);
        }
    } else {
        result = std::string{text.substr(0U, shape.close)};
        result += "\n    " + quoted_key + ": " + std::string{value} + "\n";
        result += text.substr(shape.close);
    }
    return Expected<std::string>::success(std::move(result));
}

takt::Status apply_jsonc_edit(const std::string_view path, const std::string_view key, const std::string_view value) {
    constexpr std::size_t kMaxSettingsFile{std::size_t{8U} << 20U};
    const takt::Result<std::uint32_t> mode{platform::regular_file_mode(path)};
    if (!mode.has_value()) {
        return mode.status();
    }
    const Expected<std::string> text{read_small_file(path, kMaxSettingsFile)};
    if (!text.has_value()) {
        return text.status();
    }
    const Expected<std::string> changed{set_jsonc_member(text.value(), key, value)};
    if (!changed.has_value()) {
        return changed.status();
    }
    takt::Status status{takt::Status::kOk};
    if (changed.value() != text.value()) {
        status = write_file_atomically(path, changed.value(), static_cast<mode_t>(mode.value()));
    }
    return status;
}

}  // namespace house::core
