#include "platform/fs_tree.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <string>
#include <vector>

#include "platform/expected.hpp"
#include "platform/fs_common.hpp"
#include "platform/paths.hpp"

namespace house::platform {

namespace {

using detail::Frame;
using detail::kMaxEntriesPerFolder;
using detail::kOpenFolderFlags;

[[nodiscard]] EntryKind kind_of(const struct stat& info) noexcept {
    EntryKind kind{EntryKind::kOther};
    if (S_ISDIR(info.st_mode)) {
        kind = EntryKind::kFolder;
    } else if (S_ISREG(info.st_mode)) {
        kind = EntryKind::kFile;
    } else if (S_ISLNK(info.st_mode)) {
        kind = EntryKind::kLink;
    } else {
        // sockets, FIFOs, devices
    }
    return kind;
}

[[nodiscard]] TreeEntry entry_of(const std::string_view name, const struct stat& info) noexcept {
    TreeEntry entry{};
    entry.name = name;
    entry.kind = kind_of(info);
    entry.bytes = detail::disk_bytes(info);
    entry.size = detail::logical_size(info);
    entry.device = std::uint64_t{info.st_dev};
    entry.inode = std::uint64_t{info.st_ino};
    entry.links = std::uint64_t{info.st_nlink};
    entry.mtime = std::int64_t{info.st_mtime};
    entry.mode = std::uint32_t{info.st_mode};
    return entry;
}

class Walker final {
public:
    Walker(const TreeWalkOptions& options, TreeVisitor& visitor, TreeWalkStats& stats, const dev_t device) noexcept
        : options_{&options}, visitor_{&visitor}, stats_{&stats}, device_{device} {}

    /// Walks the folder open at @p fd (described by @p info, at @p path), which the walk takes over and closes.
    void walk(const int fd, const struct stat& info, std::string& path) {
        std::vector<Frame> stack{};
        visitor_->enter_folder(entry_of(path, info), 0U);
        if (!push(stack, fd, info, path)) {
            visitor_->leave_folder(false);
            return;
        }
        // Each pass reads one entry or leaves one folder. Every folder holds at most kMaxEntriesPerFolder entries and
        // at most max_depth + 1 folders are open, so the walk ends.
        while (!stack.empty()) {
            Frame& top{stack.back()};
            const dirent* const entry{next_entry(top)};
            if (entry == nullptr) {
                path.resize(top.path_length);
                static_cast<void>(::closedir(top.stream));  // the entries are read: a failed close changes nothing
                static_cast<void>(::close(top.fd));         // nothing is lost when closing fails
                stack.pop_back();
                visitor_->leave_folder(true);
                continue;
            }
            const std::string_view name{static_cast<const char*>(entry->d_name)};
            if ((name != ".") && (name != "..")) {
                visit(stack, path, name);
            }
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
    /// Opens a directory stream on a copy of @p fd and pushes the folder; on failure counts an error and closes @p fd.
    [[nodiscard]] bool push(std::vector<Frame>& stack, const int fd, const struct stat& info, const std::string& path) {
        if (options_->on_folder) {
            options_->on_folder(path);
        }
        // fdopendir takes over the descriptor it is given: it gets a copy, and the frame keeps @p fd for *at calls.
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
        frame.path_length = path.size();
        frame.info = info;
        stack.push_back(frame);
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

    /// Examines one entry of the folder on top of @p stack: reports it, or enters it when it is a folder.
    void visit(std::vector<Frame>& stack, std::string& path, const std::string_view name) {
        const int fd{stack.back().fd};
        const std::string child_name{name};
        struct stat info{};
        if (::fstatat(fd, child_name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno != ENOENT) {  // gone meanwhile: nothing to report
                error(errno);
            }
            return;
        }
        const TreeEntry entry{entry_of(name, info)};
        if (!S_ISDIR(info.st_mode)) {
            visitor_->file(entry);
            return;
        }
        if (info.st_dev != device_) {
            visitor_->not_entered(entry, NotEntered::kMountPoint);
            return;
        }
        if (stack.size() > options_->max_depth) {
            visitor_->not_entered(entry, NotEntered::kTooDeep);
            return;
        }
        visitor_->enter_folder(entry, stack.size());
        const int child{::openat(fd, child_name.c_str(), kOpenFolderFlags)};
        struct stat opened{};
        if (child < 0) {
            error(errno);
            visitor_->leave_folder(false);
        } else if ((::fstat(child, &opened) != 0) || !detail::same_file(opened, info)) {
            // The name was replaced between fstatat and openat; only the folder that was examined may be entered.
            error(EAGAIN);
            static_cast<void>(::close(child));  // nothing is lost when closing fails
            visitor_->leave_folder(false);
        } else {
            path = join_path(path, name);
            if (!push(stack, child, opened, path)) {
                path.resize(stack.back().path_length);
                visitor_->leave_folder(false);
            }
        }
    }

    const TreeWalkOptions* options_;
    TreeVisitor* visitor_;
    TreeWalkStats* stats_;
    dev_t device_;
};

}  // namespace

takt::Status walk_tree(const std::string_view path, const TreeWalkOptions& options, TreeVisitor& visitor,
                       TreeWalkStats& stats) {
    const Expected<std::string> normalized{normalize_path(path)};
    if (!normalized.has_value() || (normalized.value() != path)) {
        return takt::Status::kInvalidArgument;
    }
    std::string current{normalized.value()};
    struct stat info{};
    if (::lstat(current.c_str(), &info) != 0) {
        return ((errno == ENOENT) || (errno == ENOTDIR)) ? takt::Status::kNotFound : takt::Status::kSystemError;
    }
    if (!S_ISDIR(info.st_mode)) {
        return takt::Status::kNotFound;
    }
    Walker walker{options, visitor, stats, info.st_dev};
    if (walker.cancelled()) {
        return takt::Status::kInterrupted;
    }
    const int fd{::open(current.c_str(), kOpenFolderFlags)};
    struct stat opened{};
    if (fd < 0) {
        return takt::Status::kSystemError;
    }
    if ((::fstat(fd, &opened) != 0) || !detail::same_file(opened, info)) {
        static_cast<void>(::close(fd));     // nothing is lost when closing fails
        return takt::Status::kSystemError;  // replaced between lstat and open
    }
    walker.walk(fd, opened, current);  // takes over fd
    return takt::Status::kOk;
}

}  // namespace house::platform
