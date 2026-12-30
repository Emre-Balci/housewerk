/// @file app_info.hpp
/// @brief What this program is: its version, and the version of taktwerk it was built with.

#ifndef HOUSE_CORE_APP_INFO_HPP
#define HOUSE_CORE_APP_INFO_HPP

#include <string_view>

namespace house::core {

/// @return Housewerk's version, "major.minor.patch", from the VERSION file.
[[nodiscard]] std::string_view version() noexcept;

/// @return the version of taktwerk this program was built with.
[[nodiscard]] std::string_view takt_version() noexcept;

}  // namespace house::core

#endif  // HOUSE_CORE_APP_INFO_HPP
