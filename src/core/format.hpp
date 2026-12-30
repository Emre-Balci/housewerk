/// @file format.hpp
/// @brief Sizes as people read them, for every front end.

#ifndef HOUSE_CORE_FORMAT_HPP
#define HOUSE_CORE_FORMAT_HPP

#include <cstdint>
#include <string>

namespace house::core {

/// @return @p bytes in binary units with one decimal from KiB up: "0 B", "512 B", "1.5 KiB", "12.0 GiB".
[[nodiscard]] std::string format_bytes(std::uint64_t bytes);

}  // namespace house::core

#endif  // HOUSE_CORE_FORMAT_HPP
