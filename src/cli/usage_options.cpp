#include "cli/usage_options.hpp"

#include <cstddef>
#include <utility>

namespace house::cli {

namespace {

[[nodiscard]] bool is_lower(const char character) noexcept {
    return (character >= 'a') && (character <= 'z');
}

[[nodiscard]] bool is_digit(const char character) noexcept {
    return (character >= '0') && (character <= '9');
}

[[nodiscard]] bool is_upper(const char character) noexcept {
    return (character >= 'A') && (character <= 'Z');
}

/// A character of an option name or a lower case word.
[[nodiscard]] bool is_name_char(const char character) noexcept {
    return is_lower(character) || is_digit(character) || (character == '-');
}

/// The end of a value: a space or a closing bracket.
[[nodiscard]] bool ends_value(const char character) noexcept {
    return (character == ' ') || (character == ']') || (character == ')') || (character == '\t');
}

[[nodiscard]] bool contains(const std::vector<std::string>& list, const std::string_view text) noexcept {
    bool found{false};
    for (std::size_t index{0U}; (index < list.size()) && !found; ++index) {
        found = (list[index] == text);
    }
    return found;
}

/// @return the words of @p value when it is `a|b|c` made of lower case words, else nothing.
[[nodiscard]] std::vector<std::string> split_choices(const std::string_view value) {
    std::vector<std::string> choices{};
    bool valid{value.find('|') != std::string_view::npos};
    std::size_t start{0U};
    for (std::size_t index{0U}; (index <= value.size()) && valid; ++index) {
        if ((index == value.size()) || (value[index] == '|')) {
            const std::string_view word{value.substr(start, index - start)};
            valid = !word.empty();
            for (std::size_t at{0U}; (at < word.size()) && valid; ++at) {
                valid = is_name_char(word[at]);
            }
            if (valid) {
                choices.emplace_back(word);
            }
            start = index + 1U;
        }
    }
    if (!valid) {
        choices.clear();
    }
    return choices;
}

[[nodiscard]] bool names_a_path(const std::string_view value) noexcept {
    return (value == "PATH") || (value == "FILE") || (value == "DIR") || (value == "FOLDER") ||
           (!value.empty() && (value[0U] == '/'));
}

void add_option(UsageInfo& info, UsageOption option) {
    bool known{false};
    for (std::size_t index{0U}; (index < info.options.size()) && !known; ++index) {
        known = (info.options[index].name == option.name);
    }
    if (!known) {
        info.options.push_back(std::move(option));
    }
}

/// @return the index after the run of characters from @p start on that satisfy @p accept.
template <typename Accept>
[[nodiscard]] std::size_t run_end(const std::string_view text, const std::size_t start, const Accept accept) noexcept {
    std::size_t end{start};
    while ((end < text.size()) && accept(text[end])) {
        ++end;
    }
    return end;
}

/// Reads the option at @p index (the text there starts with "--" and a letter) into @p info.
/// @return the index after it.
std::size_t read_option(UsageInfo& info, const std::string_view usage, const std::size_t index) {
    std::size_t end{run_end(usage, index + 2U, is_name_char)};
    UsageOption option{};
    option.name = std::string{usage.substr(index + 2U, end - index - 2U)};
    if ((end < usage.size()) && (usage[end] == '=')) {
        option.has_value = true;
        const std::size_t value_end{run_end(usage, end + 1U, [](const char c) noexcept { return !ends_value(c); })};
        const std::string_view value{usage.substr(end + 1U, value_end - end - 1U)};
        option.choices = split_choices(value);
        option.path = names_a_path(value);
        end = value_end;
    }
    add_option(info, std::move(option));
    return end;
}

/// Reads the lower case word at @p index into @p info. @return the index after it.
std::size_t read_word(UsageInfo& info, const std::string_view usage, const std::size_t index) {
    const std::size_t end{run_end(usage, index, is_name_char)};
    const std::string_view word{usage.substr(index, end - index)};
    // `item:ID` names a kind of argument, not a word to type.
    const bool is_prefix{(end < usage.size()) && (usage[end] == ':')};
    if (!is_prefix && !contains(info.words, word)) {
        info.words.emplace_back(word);
    }
    return end;
}

/// Reads the upper case word at @p index: PATH, FILE and DIR are arguments that complete files. @return the index
/// after it.
std::size_t read_placeholder(UsageInfo& info, const std::string_view usage, const std::size_t index,
                             const bool at_start) {
    const std::size_t end{run_end(usage, index, [](const char c) noexcept { return is_upper(c) || is_digit(c); })};
    if (at_start && names_a_path(usage.substr(index, end - index))) {
        info.takes_path = true;
    }
    return end;
}

}  // namespace

UsageInfo parse_usage(const std::string_view usage) {
    UsageInfo info{};
    std::size_t index{0U};
    // Each pass consumes at least one character.
    while (index < usage.size()) {
        const char character{usage[index]};
        const char before{(index == 0U) ? ' ' : usage[index - 1U]};
        const bool at_start{!(is_name_char(before) || is_upper(before) || (before == '='))};
        if (at_start && (usage.substr(index, 2U) == "--") && (index + 2U < usage.size()) &&
            is_lower(usage[index + 2U])) {
            index = read_option(info, usage, index);
        } else if (at_start && is_lower(character)) {
            index = read_word(info, usage, index);
        } else if (is_upper(character)) {
            index = read_placeholder(info, usage, index, at_start);
        } else {
            ++index;
        }
    }
    return info;
}

}  // namespace house::cli
