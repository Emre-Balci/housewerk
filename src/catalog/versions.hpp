/// @file versions.hpp
/// @brief Version numbers in folder names, compared as numbers ("1.10.0" is newer than "1.9.3").

#ifndef HOUSE_CATALOG_VERSIONS_HPP
#define HOUSE_CATALOG_VERSIONS_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace house::catalog {

/// The numbers of a dotted version ("2023.2.1" gives {2023, 2, 1}); empty when @p text is not one (it must start
/// with a digit; anything after the numbers and dots is ignored). At most 8 parts.
[[nodiscard]] std::vector<std::uint64_t> version_numbers(std::string_view text);

/// @return true when @p left is an older version than @p right (missing parts count as 0).
[[nodiscard]] bool version_less(const std::vector<std::uint64_t>& left, const std::vector<std::uint64_t>& right);

/// A VS Code extension folder name split: "ms-python.python-2024.2.0-linux-x64" is id "ms-python.python",
/// version "2024.2.0". Empty id when the name is not one.
struct ExtensionFolder final {
    std::string id;
    std::vector<std::uint64_t> version;
};
[[nodiscard]] ExtensionFolder parse_extension_folder(std::string_view name);

/// A JetBrains folder name split: "IntelliJIdea2023.2" is product "IntelliJIdea", version {2023, 2}. Empty
/// product when the name has no version.
struct ProductFolder final {
    std::string product;
    std::vector<std::uint64_t> version;
};
[[nodiscard]] ProductFolder parse_product_folder(std::string_view name);

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_VERSIONS_HPP
