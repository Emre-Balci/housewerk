#include "platform/fs_delete.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <utility>
#include <vector>

#include "platform/expected.hpp"
#include "platform/fs_common.hpp"
#include "platform/paths.hpp"

namespace house::platform {

namespace {

using detail::disk_bytes;
using detail::Frame;
using detail::kMaxEntriesPerFolder;
using detail::kOpenFolderFlags;
using detail::LinkedFile;
using detail::matches_identity;
using detail::same_file;

constexpr std::size_t kMaxPathBytes{4096U};

constexpr std::int64_t kNanosecondsPerSecond{1000000000};

[[nodiscard]] std::int64_t change_ns(const struct stat& info) noexcept {
    return S_ISDIR(info.st_mode)
               ? 0
               : ((std::int64_t{info.st_ctim.tv_sec} * kNanosecondsPerSecond) + std::int64_t{info.st_ctim.tv_nsec});
}

class Deleter final {
public:
    Deleter(const WalkOptions& options, DeleteStats& stats, const dev_t device) noexcept
        : options_{&options}, stats_{&stats}, device_{device} {}

    /// Removes a non-folder entry @p name of the folder open at @p fd.
    void remove_other(const int fd, const std::string& name, const struct stat& info) {
        const bool special{S_ISSOCK(info.st_mode) || S_ISFIFO(info.st_mode) || S_ISCHR(info.st_mode) ||
                           S_ISBLK(info.st_mode)};
        if (detail::is_newer(info, options_->newer_than) || (special && options_->keep_special)) {
            ++stats_->kept;
            return;
        }
        if (::unlinkat(fd, name.c_str(), 0) != 0) {
            if (errno != ENOENT) {
                error(errno);
            }
            return;
        }
        ++stats_->files;
        if (S_ISREG(info.st_mode) && (info.st_nlink > 1U)) {
            // The space comes back with the last link: count it when the walk has removed all of them.
            LinkedFile& file{linked_[std::make_pair(std::uint64_t{info.st_dev}, std::uint64_t{info.st_ino})]};
            file.links = info.st_nlink;
            ++file.seen;
            if (file.seen == file.links) {
                stats_->freed_bytes += disk_bytes(info);
            }
        } else {
            stats_->freed_bytes += disk_bytes(info);
        }
    }

    /// Deletes what is inside the folder open at @p fd (taken over), whose parent is open at @p parent_fd, and the
    /// folder itself unless @p keep_root.
    void walk(const int parent_fd, const int fd, const std::string& name, const struct stat& info, std::string& path,
              const bool keep_root) {
        std::vector<Frame> stack{};
        if (!push(stack, fd, name, info, path)) {
            return;
        }
        // Each pass reads one entry or closes one folder; folders hold at most kMaxEntriesPerFolder entries and at
        // most max_depth + 1 are open, so the walk ends.
        while (!stack.empty()) {
            Frame& top{stack.back()};
            const dirent* const entry{next_entry(top)};
            if (entry != nullptr) {
                const std::string_view entry_name{static_cast<const char*>(entry->d_name)};
                if ((entry_name != ".") && (entry_name != "..")) {
                    visit(stack, path, entry_name);
                }
                continue;
            }
            const bool root{stack.size() == 1U};
            const int folder_parent{root ? parent_fd : stack[stack.size() - 2U].fd};
            path.resize(top.path_length);
            static_cast<void>(::closedir(top.stream));  // the entries are read: a failed close changes nothing
            static_cast<void>(::close(top.fd));         // nothing is lost when closing fails
            if (!(root && keep_root) && !stats_->cancelled) {
                remove_folder(folder_parent, top.name, top.info);
            }
            stack.pop_back();
        }
    }

    void error(const int number) noexcept {
        if (stats_->errors == 0U) {
            stats_->first_error = number;
        }
        ++stats_->errors;
    }

    [[nodiscard]] bool cancelled() noexcept {
        if ((options_->cancel != nullptr) && options_->cancel->load(std::memory_order_relaxed)) {
            stats_->cancelled = true;
        }
        return stats_->cancelled;
    }

private:
    [[nodiscard]] bool push(std::vector<Frame>& stack, const int fd, const std::string& name, const struct stat& info,
                            const std::string& path) {
        if (options_->on_folder) {
            options_->on_folder(path);
        }
        const int copy{::fcntl(fd, F_DUPFD_CLOEXEC, 0)};
        DIR* const stream{(copy >= 0) ? ::fdopendir(copy) : nullptr};
        if (stream == nullptr) {
            error(errno);
            if (copy >= 0) {
                static_cast<void>(::close(copy));  // nothing is lost when closing fails
            }
            static_cast<void>(::close(fd));  // nothing is lost when closing fails
            return false;
        }
        Frame frame{};
        frame.fd = fd;
        frame.stream = stream;
        frame.name = name;
        frame.path_length = path.size();
        frame.info = info;  // as it was before its contents were removed, which changes its mtime and ctime
        stack.push_back(std::move(frame));
        return true;
    }

    [[nodiscard]] const dirent* next_entry(Frame& frame) noexcept {
        const dirent* entry{nullptr};
        if ((frame.read < kMaxEntriesPerFolder) && !cancelled()) {
            ++frame.read;
            // readdir() is safe on a stream no other thread uses (glibc and musl say so); this one is the walk's own.
            entry = ::readdir(frame.stream);  // NOLINT(concurrency-mt-unsafe): own stream
        }
        return entry;
    }

    /// Removes the folder @p name of the folder open at @p parent_fd, if it is still the one that was walked, old
    /// enough, and empty now.
    void remove_folder(const int parent_fd, const std::string& name, const struct stat& walked) noexcept {
        struct stat now{};
        if (detail::is_newer(walked, options_->newer_than)) {
            ++stats_->kept;
        } else if ((::fstatat(parent_fd, name.c_str(), &now, AT_SYMLINK_NOFOLLOW) != 0) || !same_file(now, walked)) {
            error(EAGAIN);  // replaced while its contents were deleted: leave whatever is there now
        } else if (::unlinkat(parent_fd, name.c_str(), AT_REMOVEDIR) == 0) {
            ++stats_->folders;
            stats_->freed_bytes += disk_bytes(walked);
        } else if ((errno == ENOTEMPTY) || (errno == EEXIST)) {
            ++stats_->kept;  // something inside was kept on purpose (or could not be removed, already counted)
        } else {
            error(errno);
        }
    }

    void visit(std::vector<Frame>& stack, std::string& path, const std::string_view entry_name) {
        const int fd{stack.back().fd};
        const std::string name{entry_name};
        struct stat info{};
        if (::fstatat(fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno != ENOENT) {
                error(errno);
            }
            return;
        }
        if (!S_ISDIR(info.st_mode)) {
            remove_other(fd, name, info);
            return;
        }
        if (info.st_dev != device_) {
            ++stats_->mounts;  // never into another file system: its folder stays, and so do the folders above it
            return;
        }
        if (stack.size() > options_->max_depth) {
            stats_->too_deep = true;
            ++stats_->kept;
            return;
        }
        const int child{::openat(fd, name.c_str(), kOpenFolderFlags)};
        struct stat opened{};
        if (child < 0) {
            error(errno);
        } else if ((::fstat(child, &opened) != 0) || !same_file(opened, info)) {
            error(EAGAIN);                      // replaced between fstatat and openat: not the folder that was examined
            static_cast<void>(::close(child));  // nothing is lost when closing fails
        } else {
            path = join_path(path, entry_name);
            static_cast<void>(push(stack, child, name, opened, path));  // push() has counted its error
        }
    }

    const WalkOptions* options_;
    DeleteStats* stats_;
    dev_t device_;
    std::map<std::pair<std::uint64_t, std::uint64_t>, LinkedFile> linked_;
};

/// Copies @p path into a NUL-terminated buffer for a system call. @return false when it does not fit.
[[nodiscard]] bool to_c_path(const std::string_view path, std::vector<char>& buffer) noexcept {
    const bool fits{path.size() < buffer.size()};
    if (fits) {
        std::copy(path.begin(), path.end(), buffer.begin());
        buffer[path.size()] = '\0';
    }
    return fits;
}

}  // namespace

namespace detail {

bool matches_identity(const struct stat& info, const PathIdentity& identity) noexcept {
    return (std::uint64_t{info.st_dev} == identity.device) && (std::uint64_t{info.st_ino} == identity.inode) &&
           (S_ISDIR(info.st_mode) == identity.folder) && (change_ns(info) == identity.change_ns);
}

takt::Status open_root(const std::string_view path, const PathIdentity& identity, int& parent_fd, std::string& name,
                       struct stat& info) {
    const Expected<std::string> normalized{normalize_path(path)};
    if (!normalized.has_value() || (normalized.value() != path) || (path == "/")) {
        return takt::Status::kInvalidArgument;
    }
    const std::string parent{parent_of(path)};
    name = std::string{name_of(path)};
    // The parent is opened as the path spells it (it may pass through a literal link such as /home -> /var/home);
    // the root itself is then examined without following anything, and must be the planned file.
    parent_fd = ::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (parent_fd < 0) {
        return ((errno == ENOENT) || (errno == ENOTDIR)) ? takt::Status::kNotFound : takt::Status::kSystemError;
    }
    takt::Status status{takt::Status::kOk};
    if (::fstatat(parent_fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
        status = (errno == ENOENT) ? takt::Status::kNotFound : takt::Status::kSystemError;
    } else if (!matches_identity(info, identity)) {
        status = takt::Status::kAlreadyExists;
    } else {
        // The planned file is still there.
    }
    if (!takt::is_ok(status)) {
        static_cast<void>(::close(parent_fd));  // nothing is lost when closing fails
        parent_fd = -1;
    }
    return status;
}

}  // namespace detail

takt::Result<PathIdentity> identify_path(const std::string_view path) noexcept {
    std::vector<char> buffer(kMaxPathBytes);
    if ((path.empty()) || (path.front() != '/') || !to_c_path(path, buffer)) {
        return takt::Result<PathIdentity>::failure(takt::Status::kInvalidArgument);
    }
    struct stat info{};
    if (::lstat(buffer.data(), &info) != 0) {
        return takt::Result<PathIdentity>::failure(
            ((errno == ENOENT) || (errno == ENOTDIR)) ? takt::Status::kNotFound : takt::Status::kSystemError);
    }
    PathIdentity identity{};
    identity.device = std::uint64_t{info.st_dev};
    identity.inode = std::uint64_t{info.st_ino};
    identity.folder = S_ISDIR(info.st_mode);
    identity.change_ns = change_ns(info);
    return takt::Result<PathIdentity>::success(identity);
}

Expected<std::string> real_path_of(const std::string_view path) {
    const Expected<std::string> normalized{normalize_path(path)};
    if (!normalized.has_value() || (normalized.value() != path)) {
        return Expected<std::string>::failure(takt::Status::kInvalidArgument);
    }
    if (path == "/") {
        return Expected<std::string>::success(std::string{"/"});
    }
    std::vector<char> folder(kMaxPathBytes);
    std::vector<char> resolved(PATH_MAX);
    if (!to_c_path(parent_of(path), folder)) {
        return Expected<std::string>::failure(takt::Status::kInvalidArgument);
    }
    if (::realpath(folder.data(), resolved.data()) == nullptr) {
        return Expected<std::string>::failure(((errno == ENOENT) || (errno == ENOTDIR)) ? takt::Status::kNotFound
                                                                                        : takt::Status::kSystemError);
    }
    return Expected<std::string>::success(join_path(std::string_view{resolved.data()}, name_of(path)));
}

takt::Status delete_tree(const DeleteTarget& target, const WalkOptions& options, DeleteStats& stats) {
    int parent_fd{-1};
    std::string name{};
    struct stat info{};
    takt::Status status{detail::open_root(target.path, target.identity, parent_fd, name, info)};
    if (!takt::is_ok(status)) {
        return status;
    }
    Deleter deleter{options, stats, info.st_dev};
    if (deleter.cancelled()) {
        status = takt::Status::kInterrupted;
    } else if (!S_ISDIR(info.st_mode)) {
        if (target.keep_root) {
            status = takt::Status::kInvalidArgument;
        } else {
            deleter.remove_other(parent_fd, name, info);
        }
    } else {
        const int fd{::openat(parent_fd, name.c_str(), kOpenFolderFlags)};
        struct stat opened{};
        if (fd < 0) {
            deleter.error(errno);
        } else if ((::fstat(fd, &opened) != 0) || !same_file(opened, info)) {
            status = takt::Status::kAlreadyExists;  // replaced between fstatat and openat
            static_cast<void>(::close(fd));         // nothing is lost when closing fails
        } else {
            std::string path{target.path};
            deleter.walk(parent_fd, fd, name, opened, path, target.keep_root);  // takes over fd
        }
    }
    static_cast<void>(::close(parent_fd));  // nothing is lost when closing fails
    return status;
}

takt::Status truncate_file(const DeleteTarget& target, std::uint64_t& freed_bytes) noexcept {
    freed_bytes = 0U;
    std::vector<char> buffer(kMaxPathBytes);
    if ((target.path == "/") || !to_c_path(target.path, buffer)) {
        return takt::Status::kInvalidArgument;
    }
    // O_NOFOLLOW: a link is never truncated through; O_NONBLOCK: a FIFO in its place cannot make the open wait.
    const int fd{::open(buffer.data(), O_WRONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    if (fd < 0) {
        const int number{errno};
        takt::Status status{takt::Status::kSystemError};
        if (number == ENOENT) {
            status = takt::Status::kNotFound;
        } else if ((number == ELOOP) || (number == EISDIR) || (number == ENXIO)) {
            status = takt::Status::kInvalidArgument;  // a link, a folder or a FIFO: not a regular file
        } else if ((number == EACCES) || (number == EPERM)) {
            status = takt::Status::kPermissionDenied;
        } else {
            // Anything else stays a system error.
        }
        return status;
    }
    takt::Status status{takt::Status::kOk};
    struct stat info{};
    if (::fstat(fd, &info) != 0) {
        status = takt::Status::kSystemError;
    } else if (!matches_identity(info, target.identity)) {
        status = takt::Status::kAlreadyExists;
    } else if (!S_ISREG(info.st_mode)) {
        status = takt::Status::kInvalidArgument;
    } else if (::ftruncate(fd, 0) != 0) {
        status = takt::Status::kSystemError;
    } else {
        freed_bytes = disk_bytes(info);
    }
    static_cast<void>(::close(fd));  // nothing is lost when closing fails
    return status;
}

}  // namespace house::platform
