#include "platform/fs_compare.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>

#include <cerrno>
#include <climits>
#include <string>
#include <vector>

static_assert(std::atomic<bool>::is_always_lock_free);

namespace house::platform {

namespace {

constexpr std::uint64_t kFnvOffset{14695981039346656037ULL};
constexpr std::uint64_t kFnvPrime{1099511628211ULL};
/// Bytes compared at a time.
constexpr std::size_t kChunk{std::size_t{64U} << 10U};
/// Interrupted or short reads tolerated per chunk: the bound of the read loop.
constexpr std::size_t kMaxReadsPerChunk{4096U};

/// An open file that closes itself.
class OpenFile final {
public:
    OpenFile() noexcept = default;
    ~OpenFile() {
        if (fd_ >= 0) {
            static_cast<void>(::close(fd_));  // nothing is lost when closing fails
        }
    }
    OpenFile(const OpenFile&) = delete;
    OpenFile& operator=(const OpenFile&) = delete;
    OpenFile(OpenFile&&) = delete;
    OpenFile& operator=(OpenFile&&) = delete;

    /// Opens @p path when it is still the regular file @p expected.
    [[nodiscard]] takt::Status open(const std::string_view path, const FileIdentity& expected) noexcept {
        if (path.empty() || (path.front() != '/') || (path.size() >= PATH_MAX)) {
            return takt::Status::kInvalidArgument;
        }
        std::vector<char> name(PATH_MAX);
        for (std::size_t index{0U}; index < path.size(); ++index) {
            name[index] = path[index];
        }
        fd_ = ::open(name.data(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (fd_ < 0) {
            const int code{errno};
            if ((code == ENOENT) || (code == ENOTDIR) || (code == ELOOP)) {
                return takt::Status::kNotFound;
            }
            return ((code == EACCES) || (code == EPERM)) ? takt::Status::kPermissionDenied : takt::Status::kSystemError;
        }
        struct stat info{};
        if (::fstat(fd_, &info) != 0) {
            return takt::Status::kSystemError;
        }
        const bool same{S_ISREG(info.st_mode) && (static_cast<std::uint64_t>(info.st_dev) == expected.device) &&
                        (static_cast<std::uint64_t>(info.st_ino) == expected.inode) &&
                        (static_cast<std::uint64_t>(info.st_size) == expected.size)};
        return same ? takt::Status::kOk : takt::Status::kNotFound;
    }

    /// Reads @p count bytes at @p offset into @p buffer (fewer at the end of the file). @return the bytes read.
    [[nodiscard]] takt::Result<std::size_t> read_at(char* const buffer, const std::size_t count,
                                                    const std::uint64_t offset) const noexcept {
        std::size_t have{0U};
        for (std::size_t pass{0U}; (have < count) && (pass < kMaxReadsPerChunk); ++pass) {
            const ssize_t got{::pread(fd_, buffer + have, count - have, static_cast<off_t>(offset + have))};
            if (got < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return takt::Result<std::size_t>::failure(takt::Status::kSystemError);
            }
            if (got == 0) {
                break;
            }
            have += static_cast<std::size_t>(got);
        }
        return takt::Result<std::size_t>::success(have);
    }

private:
    int fd_{-1};
};

void mix(std::uint64_t& hash, const char* const data, const std::size_t count) noexcept {
    for (std::size_t index{0U}; index < count; ++index) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(data[index]));
        hash *= kFnvPrime;
    }
}

}  // namespace

takt::Result<std::uint64_t> sample_hash(const std::string_view path, const FileIdentity& expected) noexcept {
    OpenFile file{};
    const takt::Status opened{file.open(path, expected)};
    if (!takt::is_ok(opened)) {
        return takt::Result<std::uint64_t>::failure(opened);
    }
    std::uint64_t hash{kFnvOffset};
    std::uint64_t size{expected.size};
    for (std::size_t byte{0U}; byte < sizeof(size); ++byte) {
        const char part{static_cast<char>(size & 0xFFU)};
        mix(hash, &part, 1U);
        size >>= 8U;
    }
    std::string buffer(kSampleBytes, '\0');  // on the heap: too big for the stack of a worker thread
    const takt::Result<std::size_t> head{file.read_at(buffer.data(), kSampleBytes, 0U)};
    if (!head.has_value()) {
        return takt::Result<std::uint64_t>::failure(head.status());
    }
    mix(hash, buffer.data(), head.value());
    if (expected.size > kSampleBytes) {
        const std::uint64_t tail_offset{(expected.size > (2U * kSampleBytes)) ? (expected.size - kSampleBytes)
                                                                              : kSampleBytes};
        const takt::Result<std::size_t> tail{file.read_at(buffer.data(), kSampleBytes, tail_offset)};
        if (!tail.has_value()) {
            return takt::Result<std::uint64_t>::failure(tail.status());
        }
        mix(hash, buffer.data(), tail.value());
    }
    return takt::Result<std::uint64_t>::success(hash);
}

takt::Result<bool> same_contents(const std::string_view a, const FileIdentity& identity_a, const std::string_view b,
                                 const FileIdentity& identity_b, const std::atomic<bool>* const cancel) noexcept {
    if (identity_a.size != identity_b.size) {
        return takt::Result<bool>::success(false);
    }
    OpenFile first{};
    OpenFile second{};
    takt::Status status{first.open(a, identity_a)};
    if (takt::is_ok(status)) {
        status = second.open(b, identity_b);
    }
    if (!takt::is_ok(status)) {
        return takt::Result<bool>::failure(status);
    }
    std::string left(kChunk, '\0');
    std::string right(kChunk, '\0');
    const std::uint64_t chunks{(identity_a.size / kChunk) + 1U};
    std::uint64_t offset{0U};
    for (std::uint64_t chunk{0U}; (chunk < chunks) && (offset < identity_a.size); ++chunk) {
        if ((cancel != nullptr) && cancel->load(std::memory_order_relaxed)) {
            return takt::Result<bool>::failure(takt::Status::kInterrupted);
        }
        const takt::Result<std::size_t> got_left{first.read_at(left.data(), kChunk, offset)};
        const takt::Result<std::size_t> got_right{second.read_at(right.data(), kChunk, offset)};
        if (!got_left.has_value() || !got_right.has_value()) {
            return takt::Result<bool>::failure(takt::Status::kSystemError);
        }
        if ((got_left.value() != got_right.value()) ||
            (left.compare(0U, got_left.value(), right, 0U, got_right.value()) != 0)) {
            return takt::Result<bool>::success(false);
        }
        if (got_left.value() == 0U) {
            break;  // shorter than its size said: what was read matched
        }
        offset += got_left.value();
    }
    return takt::Result<bool>::success(true);
}

}  // namespace house::platform
