#include "platform/random.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <utility>

#include "takt/core/assert.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

namespace {

constexpr std::size_t kMaxBytes{64U};
/// Reads of /dev/urandom: it returns up to 256 bytes at once, so a few reads and EINTR retries are plenty.
constexpr std::uint32_t kMaxReads{64U};

}  // namespace

Expected<std::string> random_hex(const std::size_t bytes) {
    TAKT_ASSERT(bytes <= kMaxBytes);
    std::array<unsigned char, kMaxBytes> buffer{};
    const int fd{::open("/dev/urandom", O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    if (fd < 0) {
        return Expected<std::string>::failure(takt::Status::kSystemError);
    }
    struct stat info{};
    // A character device, as /dev/urandom is: not a file someone put in its place.
    bool ok{(::fstat(fd, &info) == 0) && S_ISCHR(info.st_mode)};
    std::size_t used{0U};
    for (std::uint32_t read_round{0U}; ok && (used < bytes) && (read_round < kMaxReads); ++read_round) {
        const ssize_t count{::read(fd, &buffer[used], bytes - used)};
        if (count > 0) {
            used += static_cast<std::size_t>(count);
        } else if ((count < 0) && (errno == EINTR)) {
            // Interrupted: read again.
        } else {
            ok = false;
        }
    }
    static_cast<void>(::close(fd));  // nothing is lost when closing fails
    if (!ok || (used < bytes)) {
        return Expected<std::string>::failure(takt::Status::kSystemError);
    }
    constexpr std::array<char, 16U> kDigits{'0', '1', '2', '3', '4', '5', '6', '7',
                                            '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    std::string text{};
    text.reserve(bytes * 2U);
    for (std::size_t index{0U}; index < bytes; ++index) {
        text += kDigits[static_cast<std::size_t>(buffer[index] >> 4U)];
        text += kDigits[static_cast<std::size_t>(buffer[index] & 0x0FU)];
    }
    return Expected<std::string>::success(std::move(text));
}

}  // namespace house::platform
