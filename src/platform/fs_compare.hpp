/// @file fs_compare.hpp
/// @brief Telling whether files have the same contents (the duplicate finder). Reads only; uses only system calls of
///        Linux 3.10 (housewerk-light).
///
/// Each file is opened with O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC and checked, before anything is read, to be a
/// regular file with the device, inode and size the walk saw: a link, a FIFO or a file replaced since the walk is
/// never read (opening a FIFO would block), and it is reported as gone.

#ifndef HOUSE_PLATFORM_FS_COMPARE_HPP
#define HOUSE_PLATFORM_FS_COMPARE_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/core/status.hpp"

static_assert(std::atomic<bool>::is_always_lock_free);

namespace house::platform {

/// A file as the walk saw it.
struct FileIdentity final {
    std::uint64_t device{0U};
    std::uint64_t inode{0U};
    std::uint64_t size{0U};
};

/// Bytes read from the start and from the end of a file for its sample hash.
inline constexpr std::size_t kSampleBytes{std::size_t{64U} << 10U};

/// @return a 64-bit hash (FNV-1a) of the size and of at most kSampleBytes from the start and from the end of the file
///         @p path: equal contents give equal samples, so only files with equal samples need a full comparison.
///         kNotFound when it is missing, a link, not a regular file or not @p expected any more; kInvalidArgument
///         when @p path is not absolute; kPermissionDenied; kSystemError.
[[nodiscard]] takt::Result<std::uint64_t> sample_hash(std::string_view path, const FileIdentity& expected) noexcept;

/// Compares the files @p a and @p b byte by byte.
/// @return true when they have the same bytes; kNotFound, kInvalidArgument, kPermissionDenied, kSystemError as
///         sample_hash() for either; kInterrupted when @p cancel turned true meanwhile.
[[nodiscard]] takt::Result<bool> same_contents(std::string_view a, const FileIdentity& identity_a, std::string_view b,
                                               const FileIdentity& identity_b,
                                               const std::atomic<bool>* cancel) noexcept;

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_FS_COMPARE_HPP
