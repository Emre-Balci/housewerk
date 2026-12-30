/// @file fs_head.hpp
/// @brief Reading the first bytes of a file, to tell what kind it is (list-all). Reads only; uses only system calls
///        of Linux 3.10 (housewerk-light).

#ifndef HOUSE_PLATFORM_FS_HEAD_HPP
#define HOUSE_PLATFORM_FS_HEAD_HPP

#include <cstddef>
#include <string>
#include <string_view>

#include "platform/expected.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

/// The most bytes read_head() reads.
inline constexpr std::size_t kMaxHeadBytes{4096U};

/// Reads at most @p count bytes (at most kMaxHeadBytes) from the start of the regular file @p path (absolute). The
/// file is opened with O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC and checked to be a regular file before anything is
/// read, so a FIFO, a device or a link is never read (opening a FIFO would block). A shorter file gives fewer bytes.
/// @return the bytes; kNotFound when the file is missing or @p path ends in a link; kInvalidArgument when it is not a
///         regular file or @p path is not absolute; kSystemError otherwise (no permission...).
[[nodiscard]] Expected<std::string> read_head(std::string_view path, std::size_t count);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_FS_HEAD_HPP
