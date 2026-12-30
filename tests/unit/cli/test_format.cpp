#include <string>

#include "cli/format.hpp"
#include "cli/prompt.hpp"
#include "test_framework.hpp"

using house::cli::Align;
using house::cli::format_bytes;
using house::cli::Table;

TEST_CASE(bytes_in_binary_units) {
    CHECK(format_bytes(0U) == "0 B");
    CHECK(format_bytes(1023U) == "1023 B");
    CHECK(format_bytes(1024U) == "1.0 KiB");
    CHECK(format_bytes(1536U) == "1.5 KiB");
    CHECK(format_bytes(1048575U) == "1.0 MiB");
    CHECK(format_bytes(std::uint64_t{12} << 30U) == "12.0 GiB");
    CHECK(format_bytes(std::uint64_t{1} << 40U) == "1.0 TiB");
    CHECK(format_bytes(UINT64_MAX) == "16.0 EiB");
}

TEST_CASE(table_aligns_and_cuts_the_shrinking_column) {
    Table table{};
    table.column("Item", Align::kLeft, true);
    table.column("Size", Align::kRight);
    table.row({"Thumbnails", "1.5 KiB"});
    table.row({"A rather long description of an item", "12.0 GiB"});
    CHECK(table.render(0U) ==
          "Item                                      Size\n"
          "Thumbnails                             1.5 KiB\n"
          "A rather long description of an item  12.0 GiB\n");
    // 24 columns: the item column shrinks to 14, cut with an ellipsis.
    const std::string narrow{table.render(24U)};
    CHECK(narrow ==
          "Item                Size\n"
          "Thumbnails       1.5 KiB\n"
          "A rather long\xE2\x80\xA6  12.0 GiB\n");
    CHECK(house::cli::display_width("caf\xC3\xA9") == 4U);
}

TEST_CASE(answers_to_a_confirmation) {
    using house::cli::Answer;
    CHECK(house::cli::parse_answer("y") == Answer::kYes);
    CHECK(house::cli::parse_answer(" Yes ") == Answer::kYes);
    CHECK(house::cli::parse_answer("YES") == Answer::kYes);
    CHECK(house::cli::parse_answer("") == Answer::kNo);
    CHECK(house::cli::parse_answer("n") == Answer::kNo);
    CHECK(house::cli::parse_answer("yess") == Answer::kNo);
}
