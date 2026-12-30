#include "cli/file_edit.hpp"

#include <cstddef>

namespace house::cli {

namespace {

[[nodiscard]] bool is_blank_char(const char c) noexcept {
    return (c == ' ') || (c == '\t') || (c == '\r');
}

[[nodiscard]] std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && is_blank_char(text.front())) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && is_blank_char(text.back())) {
        text.remove_suffix(1U);
    }
    return text;
}

}  // namespace

std::string append_line(const std::string_view existing, const std::string_view line) {
    std::string text{existing};
    if (!text.empty() && (text.back() != '\n')) {
        text += '\n';
    }
    text += line;
    text += '\n';
    return text;
}

bool has_line(const std::string_view content, const std::string_view line) {
    const std::string_view wanted{trim(line)};
    bool found{false};
    std::size_t start{0U};
    // One pass over the content: each step moves start past a newline or ends the loop.
    while (!found && (start <= content.size())) {
        std::size_t end{content.find('\n', start)};
        if (end == std::string_view::npos) {
            end = content.size();
        }
        found = !wanted.empty() && (trim(content.substr(start, end - start)) == wanted);
        start = end + 1U;
    }
    return found;
}

std::string choose_editor(const std::string_view visual, const std::string_view editor) {
    std::string chosen{};
    if (!trim(visual).empty()) {
        chosen = std::string{trim(visual)};
    } else if (!trim(editor).empty()) {
        chosen = std::string{trim(editor)};
    } else {
        // Neither is set.
    }
    return chosen;
}

std::vector<std::string> split_command(const std::string_view text) {
    std::vector<std::string> words{};
    std::string current{};
    for (const char c : text) {
        if (is_blank_char(c)) {
            if (!current.empty()) {
                words.push_back(current);
                current.clear();
            }
        } else {
            current += c;
        }
    }
    if (!current.empty()) {
        words.push_back(current);
    }
    return words;
}

}  // namespace house::cli
