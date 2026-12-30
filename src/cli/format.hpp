/// @file format.hpp
/// @brief Text for people: sizes and tables.

#ifndef HOUSE_CLI_FORMAT_HPP
#define HOUSE_CLI_FORMAT_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/format.hpp"

namespace house::cli {

using core::format_bytes;

enum class Align : std::uint8_t { kLeft, kRight };

/// A table of text cells, printed with columns as wide as their widest cell. When it is wider than the width given to
/// render(), the column marked to shrink (the description, usually) is cut with "…" so each row stays on one line.
class Table final {
public:
    /// Adds a column titled @p title.
    void column(std::string title, Align align, bool shrinks = false);
    /// Adds a row; missing cells are empty, extra ones dropped.
    void row(std::vector<std::string> cells);
    [[nodiscard]] bool empty() const noexcept {
        return rows_.empty();
    }
    /// @return the table, header first, each line ending in '\n'. @p width 0: no limit.
    [[nodiscard]] std::string render(std::uint32_t width) const;

private:
    struct Column final {
        std::string title;
        Align align{Align::kLeft};
        bool shrinks{false};
    };
    /// The width of each column, the shrinking ones cut so the table fits @p width (0: no limit).
    [[nodiscard]] std::vector<std::size_t> column_widths(std::uint32_t width) const;
    void add_line(const std::vector<std::string>& cells, const std::vector<std::size_t>& widths,
                  std::string& text) const;

    std::vector<Column> columns_;
    std::vector<std::vector<std::string>> rows_;
};

/// @return how many characters @p text shows as (UTF-8: continuation bytes do not count).
[[nodiscard]] std::size_t display_width(std::string_view text) noexcept;

}  // namespace house::cli

#endif  // HOUSE_CLI_FORMAT_HPP
