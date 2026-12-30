/// @file columns.hpp
/// @brief Text laid out for a terminal, for the features' reports and live screens: aligned columns, sparklines, and
///        lines cut to the terminal's width (so a redrawn screen never wraps).

#ifndef HOUSE_CORE_COLUMNS_HPP
#define HOUSE_CORE_COLUMNS_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace house::core {

/// Rows of text cells printed as aligned columns, the first row the header, each line indented by two spaces.
class Columns final {
public:
    explicit Columns(std::vector<std::string> header);
    void add(std::vector<std::string> row);
    /// @return every row, its cells padded to their column's widest (in bytes: the cells are expected to be ASCII,
    ///         or to sit in the last column), each line ending in '\n'.
    [[nodiscard]] std::string render() const;

private:
    std::vector<std::vector<std::string>> rows_;
};

/// One block per value ("▁▂▃▄▅▆▇█"), scaled to the largest of them; the newest @p width values at most.
[[nodiscard]] std::string sparkline(const std::vector<std::uint64_t>& values, std::size_t width);

/// @p text with each line cut to @p width characters (UTF-8 continuation bytes do not count); 0: not cut.
[[nodiscard]] std::string cut_lines(std::string_view text, std::uint32_t width);

}  // namespace house::core

#endif  // HOUSE_CORE_COLUMNS_HPP
