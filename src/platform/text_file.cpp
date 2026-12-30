#include "platform/text_file.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <utility>

#include "platform/output.hpp"
#include "platform/paths.hpp"
#include "platform/proc.hpp"
#include "platform/random.hpp"

namespace house::platform {

namespace {

constexpr std::size_t kMaxReadAttempts{4096U};
constexpr std::size_t kTemporaryNameBytes{6U};
constexpr std::size_t kMaxTemporaryNames{16U};
constexpr mode_t kNewFileMode{0666};  // as editors make files: the umask decides
constexpr std::uint32_t kPermissionBits{07777U};

/// A file descriptor closed when it goes out of scope.
class Descriptor final {
public:
    explicit Descriptor(const int descriptor) noexcept : descriptor_{descriptor} {}
    ~Descriptor() {
        if (descriptor_ >= 0) {
            static_cast<void>(::close(descriptor_));  // whoever wrote has checked the writes
        }
    }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    Descriptor(Descriptor&&) = delete;
    Descriptor& operator=(Descriptor&&) = delete;
    [[nodiscard]] int get() const noexcept {
        return descriptor_;
    }

private:
    int descriptor_{-1};
};

[[nodiscard]] FileIdentity identity_of(const struct stat& info) noexcept {
    FileIdentity identity{};
    identity.exists = true;
    identity.device = static_cast<std::uint64_t>(info.st_dev);
    identity.inode = static_cast<std::uint64_t>(info.st_ino);
    identity.size = (info.st_size > 0) ? static_cast<std::uint64_t>(info.st_size) : 0U;
    identity.modified_ns =
        (static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000000000) + static_cast<std::int64_t>(info.st_mtim.tv_nsec);
    identity.mode = static_cast<std::uint32_t>(info.st_mode) & kPermissionBits;
    identity.uid = info.st_uid;
    identity.gid = info.st_gid;
    identity.links = static_cast<std::uint64_t>(info.st_nlink);
    return identity;
}

[[nodiscard]] takt::Status write_whole(const int descriptor, const std::string_view content) noexcept {
    const takt::Status status{write_all(descriptor, content)};
    if (!takt::is_ok(status)) {
        return status;
    }
    return (::fsync(descriptor) == 0) ? takt::Status::kOk : status_of_errno(errno);
}

/// Writes @p content into the file itself: for a file with several hard links (a rename would part them) or in a
/// folder this process may not write. The file is opened again without following a link and must be the one opened.
[[nodiscard]] takt::Status save_in_place(const std::string& path, const std::string_view content,
                                         const FileIdentity& now) {
    const Descriptor file{::open(path.c_str(), O_WRONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    if (file.get() < 0) {
        return (errno == ELOOP) ? takt::Status::kPermissionDenied : status_of_errno(errno);
    }
    struct stat info{};
    if ((::fstat(file.get(), &info) != 0) || !S_ISREG(info.st_mode) ||
        (static_cast<std::uint64_t>(info.st_ino) != now.inode)) {
        return takt::Status::kPermissionDenied;
    }
    const takt::Status written{write_all(file.get(), content)};
    if (!takt::is_ok(written)) {
        return written;
    }
    if (::ftruncate(file.get(), static_cast<off_t>(content.size())) != 0) {
        return status_of_errno(errno);
    }
    return (::fsync(file.get()) == 0) ? takt::Status::kOk : status_of_errno(errno);
}

/// Writes @p content to a new file beside @p name in @p folder and renames it over @p name. @return kOk, or
/// kPermissionDenied when the folder may not be written (the caller then writes in place), or another error.
[[nodiscard]] takt::Status save_by_rename(const int folder, const std::string& name, const std::string_view content,
                                          const FileIdentity& now) {
    std::string temporary{};
    int created{-1};
    for (std::size_t attempt{0U}; (attempt < kMaxTemporaryNames) && (created < 0); ++attempt) {
        const Expected<std::string> suffix{random_hex(kTemporaryNameBytes)};
        if (!suffix.has_value()) {
            return suffix.status();
        }
        temporary = "." + name + ".housewerk-" + suffix.value();
        created = ::openat(folder, temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if ((created < 0) && (errno != EEXIST)) {
            return status_of_errno(errno);
        }
    }
    if (created < 0) {
        return takt::Status::kSystemError;
    }
    const Descriptor file{created};
    takt::Status status{write_whole(file.get(), content)};
    if (takt::is_ok(status) && now.exists) {
        // The new file takes the old one's permissions, and as root its owner: an edit changes the text only.
        if (::geteuid() == 0U) {
            // Kept in a variable: release builds (_FORTIFY_SOURCE) refuse an ignored result. If root cannot give the
            // file back to its owner (a file system without owners), the text is still saved, with the mode kept.
            const int owned{::fchown(file.get(), now.uid, now.gid)};
            static_cast<void>(owned);  // see above
        }
        if (::fchmod(file.get(), static_cast<mode_t>(now.mode)) != 0) {
            status = status_of_errno(errno);
        }
    } else if (takt::is_ok(status)) {
        const mode_t mask{::umask(0)};
        static_cast<void>(::umask(mask));                               // has no error
        static_cast<void>(::fchmod(file.get(), kNewFileMode & ~mask));  // the file then stays private to its owner
    }
    if (takt::is_ok(status) && (::renameat(folder, temporary.c_str(), folder, name.c_str()) != 0)) {
        status = status_of_errno(errno);
    }
    if (!takt::is_ok(status)) {
        static_cast<void>(::unlinkat(folder, temporary.c_str(), 0));  // the first error is the one to report
        return status;
    }
    static_cast<void>(::fsync(folder));  // the file is complete; some file systems cannot sync a folder
    return takt::Status::kOk;
}

}  // namespace

bool same_file_state(const FileIdentity& then, const FileIdentity& now) noexcept {
    if (then.exists != now.exists) {
        return false;
    }
    return !then.exists || ((then.device == now.device) && (then.inode == now.inode) && (then.size == now.size) &&
                            (then.modified_ns == now.modified_ns));
}

Expected<FileIdentity> text_file_identity(const std::string& path) {
    const Expected<std::string> normalized{normalize_path(path)};
    if (!normalized.has_value() || (normalized.value() != path) || (path == "/")) {
        return Expected<FileIdentity>::failure(takt::Status::kInvalidArgument);
    }
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0) {
        const int error{errno};
        if (error != ENOENT) {
            return Expected<FileIdentity>::failure(status_of_errno(error));
        }
        // Missing: a new file, when its folder is there.
        const std::string folder{parent_of(path)};
        struct stat parent{};
        if ((::stat(folder.c_str(), &parent) != 0) || !S_ISDIR(parent.st_mode)) {
            return Expected<FileIdentity>::failure(takt::Status::kNotFound);
        }
        FileIdentity missing{};
        missing.writable = ::access(folder.c_str(), W_OK) == 0;
        return Expected<FileIdentity>::success(missing);
    }
    if (!S_ISREG(info.st_mode)) {
        return Expected<FileIdentity>::failure(takt::Status::kPermissionDenied);
    }
    FileIdentity identity{identity_of(info)};
    identity.writable = ::access(path.c_str(), W_OK) == 0;
    return Expected<FileIdentity>::success(identity);
}

Expected<TextFile> read_text_file(const std::string& path, const std::size_t max_bytes) {
    const Expected<FileIdentity> before{text_file_identity(path)};
    if (!before.has_value()) {
        return Expected<TextFile>::failure(before.status());
    }
    TextFile file{};
    if (!before.value().exists) {
        file.identity = before.value();
        return Expected<TextFile>::success(std::move(file));
    }
    const Descriptor descriptor{::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    if (descriptor.get() < 0) {
        const int error{errno};
        return Expected<TextFile>::failure((error == ELOOP) ? takt::Status::kPermissionDenied : status_of_errno(error));
    }
    struct stat info{};
    if ((::fstat(descriptor.get(), &info) != 0) || !S_ISREG(info.st_mode)) {
        return Expected<TextFile>::failure(takt::Status::kPermissionDenied);
    }
    if ((info.st_size > 0) && (static_cast<std::uint64_t>(info.st_size) > max_bytes)) {
        return Expected<TextFile>::failure(takt::Status::kResourceLimit);
    }
    std::string content(max_bytes + 1U, '\0');
    std::size_t total{0U};
    for (std::size_t attempt{0U}; (attempt < kMaxReadAttempts) && (total <= max_bytes); ++attempt) {
        const ssize_t count{::read(descriptor.get(), content.data() + total, (max_bytes + 1U) - total)};
        if ((count < 0) && (errno == EINTR)) {
            continue;
        }
        if (count < 0) {
            return Expected<TextFile>::failure(status_of_errno(errno));
        }
        if (count == 0) {
            break;
        }
        total += static_cast<std::size_t>(count);
    }
    if (total > max_bytes) {
        return Expected<TextFile>::failure(takt::Status::kResourceLimit);  // it grew while being read
    }
    content.resize(total);
    file.content = std::move(content);
    file.identity = identity_of(info);
    file.identity.writable = ::access(path.c_str(), W_OK) == 0;
    return Expected<TextFile>::success(std::move(file));
}

takt::Status save_text_file(const std::string& path, const std::string_view content, const FileIdentity& opened,
                            const bool overwrite_changed) {
    const Expected<FileIdentity> now{text_file_identity(path)};
    if (!now.has_value()) {
        return now.status();
    }
    if (!overwrite_changed && !same_file_state(opened, now.value())) {
        return takt::Status::kAlreadyExists;
    }
    const std::string folder_path{parent_of(path)};
    const std::string name{name_of(path)};
    const Descriptor folder{::open(folder_path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    if (folder.get() < 0) {
        return status_of_errno(errno);
    }
    if (now.value().exists && (now.value().links > 1U)) {
        return save_in_place(path, content, now.value());
    }
    const takt::Status renamed{save_by_rename(folder.get(), name, content, now.value())};
    if ((renamed == takt::Status::kPermissionDenied) && now.value().exists) {
        return save_in_place(path, content, now.value());  // the file may be writable where its folder is not
    }
    return renamed;
}

}  // namespace house::platform
