#include "cli/interactive_state.hpp"

#include <algorithm>
#include <array>

#include "cli/format.hpp"
#include "core/text.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

/// More digits than any list has items.
constexpr std::size_t kMaxDigits{9U};

[[nodiscard]] bool is_space(const char character) noexcept {
    return (character == ' ') || (character == '\t');
}

[[nodiscard]] bool is_digit(const char character) noexcept {
    return (character >= '0') && (character <= '9');
}

[[nodiscard]] char lower(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
}

[[nodiscard]] std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1U);
    }
    return text;
}

/// Reads @p text as a whole number of at most kMaxDigits digits. @return false for anything else.
[[nodiscard]] bool parse_number(const std::string_view text, std::size_t& value) noexcept {
    bool valid{!text.empty() && (text.size() <= kMaxDigits)};
    std::size_t number{0U};
    for (std::size_t index{0U}; valid && (index < text.size()); ++index) {
        if (is_digit(text[index])) {
            number = (number * 10U) + static_cast<std::size_t>(text[index] - '0');
        } else {
            valid = false;
        }
    }
    value = number;
    return valid;
}

[[nodiscard]] std::string lower_text(const std::string_view text) {
    std::string result{};
    for (const char character : text) {
        result += lower(character);
    }
    return result;
}

/// @return the command a lower case word names; kInvalid for any other word.
[[nodiscard]] PromptCommand command_of_word(const std::string& word) noexcept {
    struct Entry final {
        const char* word;
        PromptCommand command;
    };
    static constexpr std::array<Entry, 10U> kEntries{{{"g", PromptCommand::kGroup},
                                                      {"a", PromptCommand::kAll},
                                                      {"n", PromptCommand::kNone},
                                                      {"l", PromptCommand::kList},
                                                      {"p", PromptCommand::kPlan},
                                                      {"c", PromptCommand::kClean},
                                                      {"s", PromptCommand::kSave},
                                                      {"h", PromptCommand::kHelp},
                                                      {"?", PromptCommand::kHelp},
                                                      {"q", PromptCommand::kQuit}}};
    PromptCommand command{PromptCommand::kInvalid};
    for (const Entry& entry : kEntries) {
        if (word == entry.word) {
            command = entry.command;
        }
    }
    return command;
}

/// Reads the group name after `g` into @p result: the command, or the message when it is no group to clean.
void read_group(const std::string& name, PromptLine& result) {
    if (name.empty()) {
        result.message = std::string{tr("g needs a group: safe, developer, personal, system, packages or hidden")};
    } else if (!takt::is_ok(core::parse_group(name, result.group)) || !core::group_is_cleanable(result.group)) {
        result.message = fill(tr("\"{0}\" is not a group that can be cleaned: type h for help"), {name});
    } else {
        result.command = PromptCommand::kGroup;
    }
}

/// Reads one part of a list: "7" or "3-5" as numbers from..to (1-based, checked against @p count).
[[nodiscard]] takt::Status parse_part(const std::string_view part, const std::size_t count, std::size_t& from,
                                      std::size_t& to, std::string& error) {
    const std::size_t dash{part.find('-')};
    const std::string_view first{dash == std::string_view::npos ? part : part.substr(0U, dash)};
    const std::string_view last{dash == std::string_view::npos ? part : part.substr(dash + 1U)};
    takt::Status status{takt::Status::kOk};
    if (!parse_number(first, from) || !parse_number(last, to)) {
        error = fill(tr("\"{0}\" is not an item number or a range like 3-5"), {part});
        status = takt::Status::kInvalidArgument;
    } else if ((from == 0U) || (to == 0U)) {
        error = std::string{tr("item numbers start at 1")};
        status = takt::Status::kInvalidArgument;
    } else if (from > to) {
        error = fill(tr("\"{0}\" runs backwards"), {part});
        status = takt::Status::kInvalidArgument;
    } else if (to > count) {
        error = fill(tr("there is no item {0} (the list has {1})"), {std::to_string(to), std::to_string(count)});
        status = takt::Status::kInvalidArgument;
    } else {
        // A valid part.
    }
    return status;
}

}  // namespace

takt::Status parse_number_list(const std::string_view text, const std::size_t count,
                               std::vector<std::size_t>& positions, std::string& error) {
    positions.clear();
    error.clear();
    if (count == 0U) {
        error = std::string{tr("the list is empty")};
        return takt::Status::kInvalidArgument;
    }
    takt::Status status{takt::Status::kOk};
    std::vector<bool> seen(count, false);
    std::size_t parts{0U};
    std::size_t start{0U};
    // One step per character, plus one past the end to take the last part.
    for (std::size_t index{0U}; takt::is_ok(status) && (index <= text.size()); ++index) {
        const bool end{index == text.size()};
        if (end || (text[index] == ',') || is_space(text[index])) {
            if (index > start) {
                ++parts;
                std::size_t from{0U};
                std::size_t to{0U};
                status = parse_part(text.substr(start, index - start), count, from, to, error);
                for (std::size_t position{from}; takt::is_ok(status) && (position <= to); ++position) {
                    if (!seen[position - 1U]) {
                        seen[position - 1U] = true;
                        positions.push_back(position - 1U);
                    }
                }
            }
            start = index + 1U;
        }
    }
    if (takt::is_ok(status) && (parts == 0U)) {
        error = std::string{tr("no item number given")};
        status = takt::Status::kInvalidArgument;
    }
    if (!takt::is_ok(status)) {
        positions.clear();
    }
    return status;
}

PromptLine parse_prompt_line(const std::string_view line, const std::size_t count) {
    PromptLine result{};
    const std::string_view text{trim(line)};
    if (text.empty()) {
        return result;
    }
    if (is_digit(text.front())) {
        result.command = PromptCommand::kToggle;
        if (!takt::is_ok(parse_number_list(text, count, result.positions, result.message))) {
            result.command = PromptCommand::kInvalid;
        }
        return result;
    }
    std::size_t word_end{0U};
    while ((word_end < text.size()) && !is_space(text[word_end])) {
        ++word_end;
    }
    const std::string word{lower_text(text.substr(0U, word_end))};
    const std::string_view rest{trim(text.substr(word_end))};
    const PromptCommand command{command_of_word(word)};
    result.command = PromptCommand::kInvalid;
    if (command == PromptCommand::kInvalid) {
        result.message = fill(tr("\"{0}\" is not a command: type h for help"), {word});
    } else if (command == PromptCommand::kGroup) {
        read_group(lower_text(rest), result);
    } else if (!rest.empty()) {
        result.message = fill(tr("\"{0}\" takes no argument: type h for help"), {word});
    } else {
        result.command = command;
    }
    return result;
}

std::vector<ListRow> make_rows(const std::vector<core::Item>& items,
                               const std::vector<core::Measurement>& measurements) {
    std::vector<ListRow> rows{};
    const std::size_t count{std::min(items.size(), measurements.size())};
    for (std::size_t index{0U}; index < count; ++index) {
        const bool present{measurements[index].state != core::MeasureState::kAbsent};
        if (present && core::group_is_cleanable(items[index].group)) {
            rows.push_back(ListRow{index, ScanEntry{&items[index], &measurements[index]}});
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [](const ListRow& left, const ListRow& right) noexcept {
        return left.entry.item->group < right.entry.item->group;
    });
    return rows;
}

std::vector<bool> ticks_for_rows(const std::vector<ListRow>& rows, const std::vector<std::size_t>& ticked_items) {
    std::vector<bool> ticks(rows.size(), false);
    for (std::size_t position{0U}; position < rows.size(); ++position) {
        ticks[position] =
            std::find(ticked_items.begin(), ticked_items.end(), rows[position].item_index) != ticked_items.end();
    }
    return ticks;
}

void toggle_positions(std::vector<bool>& ticks, const std::vector<std::size_t>& positions) {
    for (const std::size_t position : positions) {
        if (position < ticks.size()) {
            ticks[position] = !ticks[position];
        }
    }
}

std::size_t toggle_group(std::vector<bool>& ticks, const std::vector<ListRow>& rows, const core::Group group) {
    std::size_t members{0U};
    bool all_ticked{true};
    const std::size_t count{std::min(rows.size(), ticks.size())};
    for (std::size_t position{0U}; position < count; ++position) {
        if (rows[position].entry.item->group == group) {
            ++members;
            all_ticked = all_ticked && ticks[position];
        }
    }
    for (std::size_t position{0U}; (members != 0U) && (position < count); ++position) {
        if (rows[position].entry.item->group == group) {
            ticks[position] = !all_ticked;
        }
    }
    return members;
}

std::vector<std::size_t> ticked_items(const std::vector<ListRow>& rows, const std::vector<bool>& ticks) {
    std::vector<std::size_t> items{};
    const std::size_t count{std::min(rows.size(), ticks.size())};
    for (std::size_t position{0U}; position < count; ++position) {
        if (ticks[position]) {
            items.push_back(rows[position].item_index);
        }
    }
    return items;
}

void ticks_to_settings(const std::vector<ListRow>& rows, const std::vector<bool>& ticks, core::Settings& settings) {
    const auto forget = [](std::vector<std::string>& ids, const std::string& id) {
        ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
    };
    const std::size_t count{std::min(rows.size(), ticks.size())};
    for (std::size_t position{0U}; position < count; ++position) {
        const core::Item& item{*rows[position].entry.item};
        forget(settings.checked, item.id);
        forget(settings.unchecked, item.id);
        if (ticks[position] && !item.checked_by_default) {
            settings.checked.push_back(item.id);
        } else if (!ticks[position] && item.checked_by_default) {
            settings.unchecked.push_back(item.id);
        } else {
            // As the item is by default: nothing to remember.
        }
    }
}

std::string render_list(const std::vector<ListRow>& rows, const std::vector<bool>& ticks, const std::uint32_t width) {
    if (rows.empty()) {
        return std::string{tr("Nothing found.")} + "\n";
    }
    Table table{};
    table.column("#", Align::kRight);
    table.column("", Align::kLeft);
    table.column(std::string{tr("Group")}, Align::kLeft);
    table.column(std::string{tr("Item")}, Align::kLeft);
    table.column(std::string{tr("Size")}, Align::kRight);
    table.column(std::string{tr("Note")}, Align::kLeft, true);
    std::vector<ScanEntry> ticked{};
    for (std::size_t position{0U}; position < rows.size(); ++position) {
        const ScanEntry& entry{rows[position].entry};
        const bool is_ticked{(position < ticks.size()) && ticks[position]};
        const bool first_of_group{(position == 0U) || (rows[position - 1U].entry.item->group != entry.item->group)};
        table.row({std::to_string(position + 1U), is_ticked ? "[x]" : "[ ]",
                   first_of_group ? std::string{core::group_name(entry.item->group)} : std::string{}, entry.item->name,
                   size_text(*entry.measurement), state_note(*entry.measurement)});
        if (is_ticked) {
            ticked.push_back(entry);
        }
    }
    std::string text{table.render(width)};
    const ScanTotal total{scan_total(ticked)};
    const std::string ticked_count{std::to_string(ticked.size())};
    const std::string row_count{std::to_string(rows.size())};
    text += "\n";
    if (ticked.empty()) {
        text += fill(tr("{0} of {1} ticked."), {ticked_count, row_count});
    } else if (total.partly_estimated) {
        text += fill(tr("{0} of {1} ticked, about {2}."), {ticked_count, row_count, format_bytes(total.bytes)});
    } else {
        text += fill(tr("{0} of {1} ticked, {2}."), {ticked_count, row_count, format_bytes(total.bytes)});
    }
    text += "\n";
    return text;
}

std::string help_text() {
    std::string text{};
    for (const std::string_view line :
         {tr("  3  2-5  1,4,7-9   tick or untick those items"),
          tr("  a                 tick everything        n   tick nothing"),
          tr("  g GROUP           tick or untick a group (safe, developer, personal, system, packages, hidden)"),
          tr("  l                 show the list again    p   show the plan of what is ticked"),
          tr("  c                 clean what is ticked (shows the plan and asks first), then scan again"),
          tr("  s                 save the ticks as the ones to start from"),
          tr("  h or ?            this help              q   quit")}) {
        text += line;
        text += '\n';
    }
    return text;
}

}  // namespace house::cli
