#include "cli/format.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace house::cli {

namespace {

constexpr std::string_view kEllipsis{"\xE2\x80\xA6"};  // "…"
constexpr std::size_t kGap{2U};
constexpr std::size_t kMinShrunk{8U};

/// @return the first @p width characters of @p text, cut on a character boundary.
[[nodiscard]] std::string cut(const std::string& text, const std::size_t width) {
    std::string result{};
    std::size_t shown{0U};
    for (const char character : text) {
        const bool continuation{(static_cast<unsigned char>(character) & 0xC0U) == 0x80U};
        if (!continuation) {
            if (shown == width) {
                break;
            }
            ++shown;
        }
        result += character;
    }
    return result;
}

[[nodiscard]] std::string fit(const std::string& text, const std::size_t width) {
    std::string result{text};
    if (display_width(text) > width) {
        result = (width == 0U) ? std::string{} : (cut(text, width - 1U) + std::string{kEllipsis});
    }
    return result;
}

}  // namespace

std::size_t display_width(const std::string_view text) noexcept {
    std::size_t width{0U};
    for (const char character : text) {
        if ((static_cast<unsigned char>(character) & 0xC0U) != 0x80U) {
            ++width;
        }
    }
    return width;
}

void Table::column(std::string title, const Align align, const bool shrinks) {
    columns_.push_back(Column{std::move(title), align, shrinks});
}

void Table::row(std::vector<std::string> cells) {
    cells.resize(columns_.size());
    rows_.push_back(std::move(cells));
}

std::vector<std::size_t> Table::column_widths(const std::uint32_t width) const {
    std::vector<std::size_t> widths(columns_.size(), 0U);
    std::size_t total{0U};
    for (std::size_t index{0U}; index < columns_.size(); ++index) {
        widths[index] = display_width(columns_[index].title);
        for (const std::vector<std::string>& cells : rows_) {
            widths[index] = std::max(widths[index], display_width(cells[index]));
        }
        total += widths[index] + ((index == 0U) ? 0U : kGap);
    }
    for (std::size_t index{0U}; (width != 0U) && (total > width) && (index < columns_.size()); ++index) {
        if (columns_[index].shrinks && (widths[index] > kMinShrunk)) {
            const std::size_t shrink{std::min(total - width, widths[index] - kMinShrunk)};
            widths[index] -= shrink;
            total -= shrink;
        }
    }
    return widths;
}

void Table::add_line(const std::vector<std::string>& cells, const std::vector<std::size_t>& widths,
                     std::string& text) const {
    std::string line{};
    for (std::size_t index{0U}; index < columns_.size(); ++index) {
        const std::string cell{fit(cells[index], widths[index])};
        const std::string padding(widths[index] - display_width(cell), ' ');
        line += (columns_[index].align == Align::kRight) ? (padding + cell) : (cell + padding);
        if ((index + 1U) < columns_.size()) {
            line.append(kGap, ' ');
        }
    }
    while (!line.empty() && (line.back() == ' ')) {
        line.pop_back();
    }
    text += line;
    text += '\n';
}

std::string Table::render(const std::uint32_t width) const {
    const std::vector<std::size_t> widths{column_widths(width)};
    std::vector<std::string> titles{};
    titles.reserve(columns_.size());
    for (const Column& column : columns_) {
        titles.push_back(column.title);
    }
    std::string text{};
    add_line(titles, widths, text);
    for (const std::vector<std::string>& cells : rows_) {
        add_line(cells, widths, text);
    }
    return text;
}

}  // namespace house::cli
