#include "platform/trash.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

#include "platform/expected.hpp"
#include "platform/fs_common.hpp"
#include "platform/paths.hpp"

namespace house::platform {

namespace {

constexpr mode_t kFolderMode{0700};
constexpr mode_t kInfoMode{0600};
/// The most path components a trash folder may have.
constexpr std::size_t kMaxComponents{64U};
/// The most names tried (`name`, `name.2`, ...) before giving up.
constexpr std::uint32_t kMaxNameAttempts{1000U};
/// A name in files/ is cut to this many bytes, so that ".trashinfo" and a counter still fit in NAME_MAX (255).
constexpr std::size_t kMaxTrashedName{200U};
constexpr std::string_view kInfoSuffix{".trashinfo"};
constexpr int kYearBase{1900};

/// A descriptor closed when it goes out of scope.
class Descriptor final {
public:
    Descriptor() noexcept = default;
    explicit Descriptor(const int fd) noexcept : fd_{fd} {}
    ~Descriptor() {
        reset(-1);
    }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    Descriptor(Descriptor&&) = delete;
    Descriptor& operator=(Descriptor&&) = delete;

    void reset(const int fd) noexcept {
        if (fd_ >= 0) {
            static_cast<void>(::close(fd_));  // nothing is lost when closing fails
        }
        fd_ = fd;
    }
    [[nodiscard]] int get() const noexcept {
        return fd_;
    }
    /// Gives the descriptor up without closing it.
    [[nodiscard]] int release() noexcept {
        const int fd{fd_};
        fd_ = -1;
        return fd;
    }

private:
    int fd_{-1};
};

[[nodiscard]] takt::Status status_of(const int number) noexcept {
    takt::Status status{takt::Status::kSystemError};
    if ((number == ENOENT) || (number == ENOTDIR)) {
        status = takt::Status::kNotFound;
    } else if ((number == EACCES) || (number == EPERM) || (number == EROFS)) {
        status = takt::Status::kPermissionDenied;
    } else if (number == EXDEV) {
        status = takt::Status::kNotSupported;
    } else {
        // Anything else stays a system error.
    }
    return status;
}

/// Opens the folder @p name of the folder open at @p parent_fd, making it (mode 0700) first when @p create and it is
/// missing. @p strict: never through a link (the levels the trash is responsible for).
[[nodiscard]] takt::Status open_folder_at(const int parent_fd, const std::string& name, const bool strict,
                                          const bool create, Descriptor& result) {
    const int flags{O_RDONLY | O_DIRECTORY | O_CLOEXEC | (strict ? O_NOFOLLOW : 0)};
    // At most: open, make, open again (another process may make it between).
    for (int attempt{0}; attempt < 2; ++attempt) {
        const int fd{::openat(parent_fd, name.c_str(), flags)};
        if (fd >= 0) {
            result.reset(fd);
            return takt::Status::kOk;
        }
        const int number{errno};
        if ((number == ELOOP) || (number == ENOTDIR)) {
            return takt::Status::kInvalidArgument;  // a link (when strict) or not a folder
        }
        if (number != ENOENT) {
            return status_of(number);
        }
        if (!create) {
            return takt::Status::kNotFound;
        }
        if ((::mkdirat(parent_fd, name.c_str(), kFolderMode) != 0) && (errno != EEXIST)) {
            return status_of(errno);
        }
    }
    return takt::Status::kSystemError;
}

[[nodiscard]] std::vector<std::string> components_of(const std::string_view path) {
    std::vector<std::string> parts{};
    std::size_t start{1U};
    while (start < path.size()) {
        std::size_t end{path.find('/', start)};
        if (end == std::string_view::npos) {
            end = path.size();
        }
        parts.emplace_back(path.substr(start, end - start));
        start = end + 1U;
    }
    return parts;
}

/// Opens the trash folder, files/ and info/ (making what is missing).
[[nodiscard]] takt::Status open_trash(const TrashLocation& trash, Descriptor& files, Descriptor& info) {
    const Expected<std::string> normalized{normalize_path(trash.folder)};
    if (!normalized.has_value() || (normalized.value() != trash.folder) || (trash.folder == "/")) {
        return takt::Status::kInvalidArgument;
    }
    const std::vector<std::string> parts{components_of(trash.folder)};
    if (parts.empty() || (parts.size() > kMaxComponents)) {
        return takt::Status::kInvalidArgument;
    }
    // The last levels are the trash's own: never through a link. What is above them is the path to it, which may pass
    // through links (/home -> /var/home) as the planner's paths do.
    const std::size_t strict_levels{trash.shared ? 2U : 1U};
    Descriptor current{::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    if (current.get() < 0) {
        return status_of(errno);
    }
    for (std::size_t index{0U}; index < parts.size(); ++index) {
        const bool strict{index + strict_levels >= parts.size()};
        // The administrator makes $topdir/.Trash: it is never made here.
        const bool create{!trash.shared || (index + 2U != parts.size())};
        Descriptor next{};
        const takt::Status status{open_folder_at(current.get(), parts[index], strict, create, next)};
        if (!takt::is_ok(status)) {
            return status;
        }
        current.reset(next.release());
    }
    if (!trash.topdir.empty()) {
        struct stat own{};
        if (::fstat(current.get(), &own) != 0) {
            return status_of(errno);
        }
        if (own.st_uid != trash.uid) {
            return takt::Status::kPermissionDenied;
        }
    }
    takt::Status status{open_folder_at(current.get(), "files", true, true, files)};
    if (takt::is_ok(status)) {
        status = open_folder_at(current.get(), "info", true, true, info);
    }
    return status;
}

/// Writes all of @p text to @p fd. Bounded: each pass writes at least one byte or fails, and a signal is retried a
/// limited number of times.
[[nodiscard]] bool write_all(const int fd, const std::string& text) noexcept {
    std::size_t done{0U};
    std::size_t passes{0U};
    const std::size_t limit{text.size() + 64U};
    while ((done < text.size()) && (passes < limit)) {
        ++passes;
        const ssize_t written{::write(fd, text.data() + done, text.size() - done)};
        if (written > 0) {
            done += static_cast<std::size_t>(written);
        } else if ((written < 0) && (errno != EINTR)) {
            break;
        } else {
            // Interrupted: try again.
        }
    }
    return done == text.size();
}

/// The folders a move works in.
struct Folders final {
    int parent{-1};  ///< the folder the root is in
    int files{-1};   ///< files/ of the trash
    int info{-1};    ///< info/ of the trash
};

/// Tries the trash name @p candidate: creates info/<candidate>.trashinfo exclusively with @p text, then renames the
/// root @p name into files/<candidate>.
/// @return kOk when moved; kAlreadyExists when the name is taken (nothing was changed); another status when it failed,
///         after removing the .trashinfo it had just made.
[[nodiscard]] takt::Status claim_and_move(const Folders& folders, const std::string& name, const std::string& candidate,
                                          const std::string& text) {
    const std::string info_name{candidate + std::string{kInfoSuffix}};
    // An orphan in files/ without its .trashinfo must not be replaced by the rename.
    struct stat existing{};
    if (::fstatat(folders.files, candidate.c_str(), &existing, AT_SYMLINK_NOFOLLOW) == 0) {
        return takt::Status::kAlreadyExists;
    }
    if (errno != ENOENT) {
        return status_of(errno);
    }
    const int created{
        ::openat(folders.info, info_name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, kInfoMode)};
    if (created < 0) {
        return (errno == EEXIST) ? takt::Status::kAlreadyExists : status_of(errno);
    }
    const bool written{write_all(created, text) && (::fsync(created) == 0)};
    static_cast<void>(::close(created));  // the text is on the disk already (fsync)
    takt::Status status{written ? takt::Status::kOk : takt::Status::kSystemError};
    if (written && (::renameat(folders.parent, name.c_str(), folders.files, candidate.c_str()) != 0)) {
        status = status_of(errno);
    }
    if (!takt::is_ok(status)) {
        static_cast<void>(::unlinkat(folders.info, info_name.c_str(), 0));  // the one we made
    }
    return status;
}

[[nodiscard]] std::string two_digits(const int value) {
    std::string text{};
    text += static_cast<char>('0' + ((value / 10) % 10));
    text += static_cast<char>('0' + (value % 10));
    return text;
}

}  // namespace

Expected<TrashLocation> choose_trash(const TrashChoice& choice, const std::vector<Mount>& mounts,
                                     const SharedTrashCheck& shared_usable) {
    const Mount* const mount{mount_of(mounts, choice.root_path)};
    // A mount that holds the file but is not its own device is a different mount than the one the list shows (a stale
    // list): not trusted.
    const bool known{(mount != nullptr) && (mount->device == choice.root_device)};
    if ((mount != nullptr) && known && !is_walkable(mount->kind)) {
        return Expected<TrashLocation>::failure(takt::Status::kNotSupported);
    }
    TrashLocation location{};
    location.uid = choice.uid;
    if (!choice.home_trash.empty() && (choice.home_device != 0U) && (choice.home_device == choice.root_device)) {
        location.folder = choice.home_trash;
        return Expected<TrashLocation>::success(std::move(location));
    }
    if (!known) {
        return Expected<TrashLocation>::failure(takt::Status::kNotSupported);
    }
    location.topdir = mount->mount_point;
    const std::string uid{std::to_string(choice.uid)};
    if (shared_usable && shared_usable(location.topdir)) {
        location.folder = join_path(join_path(location.topdir, ".Trash"), uid);
        location.shared = true;
    } else {
        location.folder = join_path(location.topdir, ".Trash-" + uid);
    }
    return Expected<TrashLocation>::success(std::move(location));
}

bool shared_trash_usable(const std::string_view topdir) {
    struct stat info{};
    const std::string folder{join_path(topdir, ".Trash")};
    return (::lstat(folder.c_str(), &info) == 0) && S_ISDIR(info.st_mode) && ((info.st_mode & S_ISVTX) != 0U);
}

takt::Result<std::uint64_t> nearest_device(const std::string_view path) {
    std::string folder{path};
    // As deep as a path may be.
    for (std::size_t round{0U}; round < 512U; ++round) {
        const takt::Result<std::uint64_t> device{device_of(folder)};
        if (device.has_value()) {
            return device;
        }
        if ((folder == "/") || folder.empty()) {
            break;
        }
        folder = std::string{parent_of(folder)};
    }
    return takt::Result<std::uint64_t>::failure(takt::Status::kNotFound);
}

std::string percent_encode_path(const std::string_view text) {
    constexpr std::string_view kHex{"0123456789ABCDEF"};
    std::string encoded{};
    for (const char letter : text) {
        const bool plain{((letter >= 'a') && (letter <= 'z')) || ((letter >= 'A') && (letter <= 'Z')) ||
                         ((letter >= '0') && (letter <= '9')) || (letter == '-') || (letter == '_') ||
                         (letter == '.') || (letter == '~') || (letter == '/')};
        if (plain) {
            encoded += letter;
        } else {
            const std::size_t byte{static_cast<unsigned char>(letter)};
            encoded += '%';
            encoded += kHex[byte >> 4U];
            encoded += kHex[byte & 0x0FU];
        }
    }
    return encoded;
}

std::string make_trash_info(const std::string_view path, const std::int64_t deletion_time) {
    const std::time_t seconds{static_cast<std::time_t>(deletion_time)};
    struct tm local{};
    std::string date{};
    if (::localtime_r(&seconds, &local) != nullptr) {
        date = std::to_string(local.tm_year + kYearBase);
        while (date.size() < 4U) {
            date.insert(date.begin(), '0');
        }
        date += '-' + two_digits(local.tm_mon + 1) + '-' + two_digits(local.tm_mday) + 'T' + two_digits(local.tm_hour) +
                ':' + two_digits(local.tm_min) + ':' + two_digits(local.tm_sec);
    }
    return "[Trash Info]\nPath=" + percent_encode_path(path) + "\nDeletionDate=" + date + "\n";
}

takt::Status prepare_trash(const TrashLocation& trash) {
    Descriptor files{};
    Descriptor info{};
    return open_trash(trash, files, info);
}

takt::Status move_to_trash(const DeleteTarget& target, const TrashLocation& trash, const std::int64_t deletion_time,
                           std::string& trashed_name) {
    trashed_name.clear();
    if (target.keep_root || is_inside(target.path, trash.folder) || is_inside(trash.folder, target.path)) {
        return takt::Status::kInvalidArgument;
    }
    int parent = -1;
    std::string name{};
    struct stat root{};
    takt::Status status{detail::open_root(target.path, target.identity, parent, name, root)};
    if (!takt::is_ok(status)) {
        return status;
    }
    const Descriptor parent_fd{parent};
    Descriptor files{};
    Descriptor info{};
    status = open_trash(trash, files, info);
    if (!takt::is_ok(status)) {
        return status;
    }
    struct stat trash_files{};
    if (::fstat(files.get(), &trash_files) != 0) {
        return status_of(errno);
    }
    if (trash_files.st_dev != root.st_dev) {
        return takt::Status::kNotSupported;  // never copied across file systems
    }
    // The path as the specification wants it: relative to the top directory for a topdir trash.
    std::string recorded{target.path};
    if (!trash.topdir.empty() && is_inside(target.path, trash.topdir) && (target.path != trash.topdir)) {
        recorded = target.path.substr((trash.topdir == "/") ? 1U : (trash.topdir.size() + 1U));
    }
    const std::string text{make_trash_info(recorded, deletion_time)};
    const std::string base{name.substr(0U, kMaxTrashedName)};
    status = takt::Status::kAlreadyExists;
    for (std::uint32_t attempt{1U}; (attempt <= kMaxNameAttempts) && (status == takt::Status::kAlreadyExists);
         ++attempt) {
        const std::string candidate{(attempt == 1U) ? base : (base + "." + std::to_string(attempt))};
        status = claim_and_move(Folders{parent_fd.get(), files.get(), info.get()}, name, candidate, text);
        if (takt::is_ok(status)) {
            trashed_name = candidate;
        }
    }
    return status;
}

}  // namespace house::platform
