#include "catalog/versions.hpp"

#include <cstddef>
#include <utility>

namespace house::catalog {

namespace {

constexpr std::size_t kMaxParts{8U};
/// More digits in one part than any real version has: a longer run is not a version.
constexpr std::size_t kMaxDigits{12U};

[[nodiscard]] bool is_digit(const char character) noexcept {
    return (character >= '0') && (character <= '9');
}

}  // namespace

std::vector<std::uint64_t> version_numbers(const std::string_view text) {
    std::vector<std::uint64_t> numbers{};
    std::size_t index{0U};
    bool valid{!text.empty() && is_digit(text.front())};
    while (valid && (index < text.size()) && (numbers.size() < kMaxParts)) {
        std::uint64_t value{0U};
        std::size_t digits{0U};
        while ((index < text.size()) && is_digit(text[index]) && (digits <= kMaxDigits)) {
            value = (value * 10U) + static_cast<std::uint64_t>(text[index] - '0');
            ++index;
            ++digits;
        }
        if ((digits == 0U) || (digits > kMaxDigits)) {
            valid = false;
            break;
        }
        numbers.push_back(value);
        // Another part follows only after a dot and a digit.
        if (((index + 1U) < text.size()) && (text[index] == '.') && is_digit(text[index + 1U])) {
            ++index;
        } else {
            break;
        }
    }
    if (!valid) {
        numbers.clear();
    }
    return numbers;
}

bool version_less(const std::vector<std::uint64_t>& left, const std::vector<std::uint64_t>& right) {
    const std::size_t parts{(left.size() > right.size()) ? left.size() : right.size()};
    bool less{false};
    for (std::size_t index{0U}; index < parts; ++index) {
        const std::uint64_t a{(index < left.size()) ? left[index] : 0U};
        const std::uint64_t b{(index < right.size()) ? right[index] : 0U};
        if (a != b) {
            less = a < b;
            break;
        }
    }
    return less;
}

ExtensionFolder parse_extension_folder(const std::string_view name) {
    ExtensionFolder folder{};
    // The id is publisher.name, which may hold '-': the version starts after the first '-' that a digit follows and
    // whose text is a version of at least three parts.
    for (std::size_t dash{name.find('-')}; dash != std::string_view::npos; dash = name.find('-', dash + 1U)) {
        const std::string_view rest{name.substr(dash + 1U)};
        std::vector<std::uint64_t> version{version_numbers(rest)};
        if (version.size() >= 3U) {
            const std::string_view id{name.substr(0U, dash)};
            if (id.find('.') != std::string_view::npos) {
                folder.id = std::string{id};
                folder.version = std::move(version);
            }
            break;
        }
    }
    return folder;
}

ProductFolder parse_product_folder(const std::string_view name) {
    ProductFolder folder{};
    std::size_t index{0U};
    while ((index < name.size()) && !is_digit(name[index])) {
        ++index;
    }
    if ((index > 0U) && (index < name.size())) {
        std::vector<std::uint64_t> version{version_numbers(name.substr(index))};
        if (version.size() >= 2U) {
            folder.product = std::string{name.substr(0U, index)};
            folder.version = std::move(version);
        }
    }
    return folder;
}

}  // namespace house::catalog
