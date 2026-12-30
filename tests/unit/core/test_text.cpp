#include <string>

#include "core/text.hpp"
#include "test_framework.hpp"

using house::core::fill;
using house::core::tr;

TEST_CASE(tr_returns_the_english_text_without_translations) {
    CHECK(tr("Hello") == "Hello");
    CHECK(tr("").empty());
}

TEST_CASE(fill_replaces_numbered_placeholders) {
    CHECK(fill("Freed {0} from {1} items.", {"1.5 KiB", "3"}) == "Freed 1.5 KiB from 3 items.");
    CHECK(fill("{1} before {0}", {"a", "b"}) == "b before a");
    CHECK(fill("{0} and {0}", {"x"}) == "x and x");
}

TEST_CASE(fill_keeps_missing_and_unknown_placeholders_visible) {
    CHECK(fill("{0} {1} {2}", {"a"}) == "a {1} {2}");
    CHECK(fill("no placeholders", {"a"}) == "no placeholders");
    CHECK(fill("{x} {} {0", {"a"}) == "{x} {} {0");
    CHECK(fill("{", {}) == "{");
    CHECK(fill("", {"a"}).empty());
}

TEST_CASE(fill_uses_at_most_nine_values) {
    CHECK(fill("{8}{9}", {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"}) == "8{9}");
}
