#include "core/columns.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace house::core {

namespace {

constexpr std::string_view kIndent{"  "};
constexpr std::size_t kGap{2U};

[[nodiscard]] bool is_continuation(const char character) noexcept {
    return (static_cast<unsigned char>(character) & 0xC0U) == 0x80U;
}

/// The characters @p text shows as: UTF-8 continuation bytes do not count.
[[nodiscard]] std::size_t shown_width(const std::string_view text) noexcept {
    return static_cast<std::size_t>(
        std::count_if(text.begin(), text.end(), [](const char character) { return !is_continuation(character); }));
}

}  // namespace

Columns::Columns(std::vector<std::string> header) {
    rows_.push_back(std::move(header));
}

void Columns::add(std::vector<std::string> row) {
    rows_.push_back(std::move(row));
}

std::string Columns::render() const {
    std::vector<std::size_t> widths{};
    for (const std::vector<std::string>& row : rows_) {
        widths.resize(std::max(widths.size(), row.size()), 0U);
        for (std::size_t column{0U}; column < row.size(); ++column) {
            widths[column] = std::max(widths[column], shown_width(row[column]));
        }
    }
    std::string text{};
    for (const std::vector<std::string>& row : rows_) {
        std::string line{kIndent};
        for (std::size_t column{0U}; column < row.size(); ++column) {
            line += row[column];
            if ((column + 1U) < row.size()) {
                line.append((widths[column] - shown_width(row[column])) + kGap, ' ');
            }
        }
        text += line + "\n";
    }
    return text;
}

std::string sparkline(const std::vector<std::uint64_t>& values, const std::size_t width) {
    static constexpr std::array<std::string_view, 8U> kBlocks{"▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
    const std::size_t shown{std::min(values.size(), width)};
    const auto first{values.end() - static_cast<std::ptrdiff_t>(shown)};
    const std::uint64_t largest{(shown == 0U) ? 0U : *std::max_element(first, values.end())};
    std::string text{};
    for (auto value{first}; value != values.end(); ++value) {
        // 0 is the lowest block, the largest the highest; the rest in between, rounded down.
        const std::size_t level{(largest == 0U) ? 0U : ((*value * (kBlocks.size() - 1U)) / largest)};
        text += kBlocks[std::min(level, kBlocks.size() - 1U)];
    }
    return text;
}

std::string cut_lines(const std::string_view text, const std::uint32_t width) {
    if (width == 0U) {
        return std::string{text};
    }
    std::string result{};
    std::size_t shown{0U};
    bool cutting{false};
    for (const char character : text) {
        if (character == '\n') {
            result += character;
            shown = 0U;
            cutting = false;
            continue;
        }
        // A UTF-8 continuation byte belongs to the character before it: kept or dropped with it.
        if (!is_continuation(character)) {
            cutting = shown >= width;
            shown += cutting ? 0U : 1U;
        }
        if (!cutting) {
            result += character;
        }
    }
    return result;
}

}  // namespace house::core
