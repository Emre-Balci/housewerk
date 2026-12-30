/// @file random.hpp
/// @brief Random bytes from the kernel, for ids no client can guess (plan ids).

#ifndef HOUSE_PLATFORM_RANDOM_HPP
#define HOUSE_PLATFORM_RANDOM_HPP

#include <cstddef>
#include <string>

#include "platform/expected.hpp"

namespace house::platform {

/// @return @p bytes random bytes written as lower-case hex (2 * @p bytes characters), read from /dev/urandom
///         (getrandom() needs Linux 3.17, newer than the light build's baseline). kSystemError when it cannot be read.
/// @pre bytes <= 64
[[nodiscard]] Expected<std::string> random_hex(std::size_t bytes);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_RANDOM_HPP
