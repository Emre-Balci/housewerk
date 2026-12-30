/// @file trusted_file.hpp
/// @brief Reading configuration that only root may change (/etc/housewerk/policy.json).

#ifndef HOUSE_PLATFORM_TRUSTED_FILE_HPP
#define HOUSE_PLATFORM_TRUSTED_FILE_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "platform/expected.hpp"

namespace house::platform {

/// Reads @p path when it is a regular file owned by root that neither its group nor others may write, without
/// following a link at its last component and without blocking on a FIFO.
/// @return its content; kNotFound when it does not exist; kPermissionDenied when it is not such a file (a link, a
///         FIFO, owned by someone else, writable by others) or cannot be read; kResourceLimit above @p max_bytes;
///         kInvalidArgument for a path that is not absolute; kSystemError otherwise.
[[nodiscard]] Expected<std::string> read_root_owned_file(std::string_view path, std::size_t max_bytes);

/// The checks of read_root_owned_file() on a file's owner and mode, apart so tests can run them without root.
[[nodiscard]] bool is_root_owned_mode(std::uint32_t owner, std::uint32_t mode) noexcept;

/// @return true when @p folder exists and this process may not enter it (EACCES): a file in it can then be neither
///         read nor told apart from a missing one.
[[nodiscard]] bool folder_closed_to_us(std::string_view folder);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_TRUSTED_FILE_HPP
