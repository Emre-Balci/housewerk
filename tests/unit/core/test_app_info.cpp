#include <cstddef>
#include <string_view>

#include "core/app_info.hpp"
#include "house/version.hpp"
#include "test_framework.hpp"

TEST_CASE(version_is_the_generated_one) {
    const std::string_view version{house::core::version()};
    CHECK(version == std::string_view{HOUSE_VERSION_STRING});
    CHECK(!version.empty());
}

TEST_CASE(version_has_major_minor_patch) {
    const std::string_view version{house::core::version()};
    std::size_t dots{0U};
    for (const char character : version) {
        if (character == '.') {
            ++dots;
        }
    }
    CHECK(dots == 2U);
}

TEST_CASE(takt_version_is_not_empty) {
    CHECK(!house::core::takt_version().empty());
}
