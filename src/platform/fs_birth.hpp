/// @file fs_birth.hpp
/// @brief When a file was made (its birth time), where the kernel and the file system know it: statx(STATX_BTIME),
///        Linux 4.11. Reads only. On an older kernel (housewerk-light's) the answer is kNotSupported, never an error.

#ifndef HOUSE_PLATFORM_FS_BIRTH_HPP
#define HOUSE_PLATFORM_FS_BIRTH_HPP

#include <cstdint>
#include <string_view>

#include "takt/core/status.hpp"

namespace house::platform {

/// @return the birth time of @p path (absolute; a final symbolic link is not followed), in seconds since the epoch.
///         kInvalidArgument for a path that is not absolute; kNotFound when it is missing; kNotSupported when the
///         kernel (before 4.11) or the file system (tmpfs before 5.x, NFS, ext3) does not record it; kSystemError
///         otherwise.
[[nodiscard]] takt::Result<std::int64_t> birth_time(std::string_view path) noexcept;

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_FS_BIRTH_HPP
