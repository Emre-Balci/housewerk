#include "platform/fs_walk.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "platform/fs_common.hpp"
#include "platform/paths.hpp"

namespace house::platform {

namespace {

using detail::disk_bytes;
using detail::Frame;
using detail::kMaxEntriesPerFolder;
using detail::kOpenFolderFlags;
using detail::LinkedFile;
using detail::logical_size;

class Measurer final {
public:
    Measurer(const WalkOptions& options, TreeStats& stats, const dev_t device) noexcept
        : options_{&options}, stats_{&stats}, device_{device} {}

    /// Walks the folder open at @p fd (described by @p info, at @p path), which the walk takes over and closes.
    /// Iterative, with one open folder per level: depth and descriptors are bounded by max_depth.
    void walk(const int fd, const struct stat& info, std::string& path, const bool count_root) {
        std::vector<Frame> stack{};
        if (!push(stack, fd, info, path)) {
            return;
        }
        // Each pass reads one entry or closes one folder. Every folder holds at most kMaxEntriesPerFolder entries and
        // at most max_depth folders are open, so the walk ends.
        while (!stack.empty()) {
            Frame& top{stack.back()};
            const dirent* const entry{next_entry(top)};
            if (entry == nullptr) {
                const bool root{stack.size() == 1U};
                path.resize(top.path_length);
                if (!root || count_root) {
                    count_folder(top.info);
                }
                close_frame(top);
                stack.pop_back();
                continue;
            }
            const std::string_view name{static_cast<const char*>(entry->d_name)};
            if ((name != ".") && (name != "..")) {
                visit(stack, path, name);
            }
        }
    }

    /// Counts a folder's own space (its entries are counted as they are read).
    void count_folder(const struct stat& info) noexcept {
        if (is_newer(info)) {
            ++stats_->newer;
        } else {
            ++stats_->folders;
            stats_->bytes += disk_bytes(info);
        }
    }

    /// Counts anything that is not a folder: a file, a link, a socket...
    void count_other(const struct stat& info) {
        if (is_newer(info)) {
            ++stats_->newer;
            return;
        }
        ++stats_->files;
        if (S_ISREG(info.st_mode) && (info.st_nlink > 1U)) {
            LinkedFile& file{linked_[std::make_pair(std::uint64_t{info.st_dev}, std::uint64_t{info.st_ino})]};
            file.links = info.st_nlink;
            ++file.seen;
            file.bytes = disk_bytes(info);
            file.logical = logical_size(info);
        } else {
            stats_->bytes += disk_bytes(info);
            stats_->logical_bytes += logical_size(info);
        }
    }

    /// Adds the hard-linked files: freed when every link was inside the tree, shared otherwise.
    void finish() noexcept {
        for (const auto& entry : linked_) {
            const LinkedFile& file{entry.second};
            if (file.seen >= file.links) {
                stats_->bytes += file.bytes;
                stats_->logical_bytes += file.logical;
            } else {
                stats_->shared_bytes += file.bytes;
            }
        }
        linked_.clear();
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
    [[nodiscard]] bool is_newer(const struct stat& info) const noexcept {
        return detail::is_newer(info, options_->newer_than);
    }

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

    /// @return the next entry of @p frame; nullptr at its end, at the entry limit, or when cancelled.
    [[nodiscard]] const dirent* next_entry(Frame& frame) noexcept {
        const dirent* entry{nullptr};
        if ((frame.read < kMaxEntriesPerFolder) && !cancelled()) {
            ++frame.read;
            // readdir() is safe on a stream no other thread uses (glibc and musl say so); this one is the walk's own.
            entry = ::readdir(frame.stream);  // NOLINT(concurrency-mt-unsafe): own stream
        }
        return entry;
    }

    static void close_frame(Frame& frame) noexcept {
        static_cast<void>(::closedir(frame.stream));  // the entries are read: a failed close changes nothing
        static_cast<void>(::close(frame.fd));         // nothing is lost when closing fails
    }

    /// Examines one entry of the folder on top of @p stack: counts it, or pushes it when it is a folder to enter.
    void visit(std::vector<Frame>& stack, std::string& path, const std::string_view name) {
        const int fd{stack.back().fd};
        const std::string child_name{name};
        struct stat info{};
        if (::fstatat(fd, child_name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno != ENOENT) {  // gone meanwhile: nothing to count
                error(errno);
            }
            return;
        }
        if (!S_ISDIR(info.st_mode)) {
            count_other(info);
            return;
        }
        if (info.st_dev != device_) {
            ++stats_->mounts;
            return;
        }
        if (stack.size() > options_->max_depth) {
            stats_->too_deep = true;
            return;
        }
        const int child{::openat(fd, child_name.c_str(), kOpenFolderFlags)};
        struct stat opened{};
        if (child < 0) {
            error(errno);
        } else if ((::fstat(child, &opened) != 0) || !detail::same_file(opened, info)) {
            // The name was replaced between fstatat and openat; only the folder that was examined may be entered.
            error(EAGAIN);
            static_cast<void>(::close(child));  // nothing is lost when closing fails
        } else {
            path = join_path(path, name);
            static_cast<void>(push(stack, child, opened, path));  // push() has counted its error
        }
    }

    const WalkOptions* options_;
    TreeStats* stats_;
    dev_t device_;
    std::map<std::pair<std::uint64_t, std::uint64_t>, LinkedFile> linked_;
};

}  // namespace

takt::Status measure_tree(const std::string_view path, const WalkOptions& options, TreeStats& stats) {
    const Expected<std::string> normalized{normalize_path(path)};
    if (!normalized.has_value() || (normalized.value() != path)) {
        return takt::Status::kInvalidArgument;
    }
    std::string current{normalized.value()};
    struct stat info{};
    if (::lstat(current.c_str(), &info) != 0) {
        return (errno == ENOENT) || (errno == ENOTDIR) ? takt::Status::kNotFound : takt::Status::kSystemError;
    }
    Measurer measurer{options, stats, info.st_dev};
    if (measurer.cancelled()) {
        return takt::Status::kInterrupted;
    }
    if (!S_ISDIR(info.st_mode)) {
        measurer.count_other(info);
    } else {
        const int fd{::open(current.c_str(), kOpenFolderFlags)};
        struct stat opened{};
        if (fd < 0) {
            measurer.error(errno);
        } else if ((::fstat(fd, &opened) != 0) || !detail::same_file(opened, info)) {
            measurer.error(EAGAIN);          // replaced between lstat and open
            static_cast<void>(::close(fd));  // nothing is lost when closing fails
        } else {
            measurer.walk(fd, opened, current, options.include_root);  // takes over fd
        }
    }
    measurer.finish();
    return takt::Status::kOk;
}

takt::Result<std::uint32_t> regular_file_mode(const std::string_view path) noexcept {
    std::vector<char> buffer(4096U);
    if (path.empty() || (path.front() != '/') || (path.size() >= buffer.size()) ||
        (path.find('\0') != std::string_view::npos)) {
        return takt::Result<std::uint32_t>::failure(takt::Status::kInvalidArgument);
    }
    std::copy(path.begin(), path.end(), buffer.begin());
    struct stat info{};
    if (::lstat(buffer.data(), &info) != 0) {
        return takt::Result<std::uint32_t>::failure(takt::Status::kNotFound);
    }
    if (!S_ISREG(info.st_mode)) {
        return takt::Result<std::uint32_t>::failure(takt::Status::kInvalidArgument);
    }
    return takt::Result<std::uint32_t>::success(std::uint32_t{info.st_mode} & 07777U);
}

takt::Result<std::uint32_t> owner_of(const std::string_view path) noexcept {
    std::vector<char> buffer(4096U);
    if (path.empty() || (path.front() != '/') || (path.size() >= buffer.size()) ||
        (path.find('\0') != std::string_view::npos)) {
        return takt::Result<std::uint32_t>::failure(takt::Status::kInvalidArgument);
    }
    std::copy(path.begin(), path.end(), buffer.begin());
    struct stat info{};
    if (::lstat(buffer.data(), &info) != 0) {
        return takt::Result<std::uint32_t>::failure(takt::Status::kNotFound);
    }
    return takt::Result<std::uint32_t>::success(std::uint32_t{info.st_uid});
}

}  // namespace house::platform

namespace house::platform {

takt::Result<std::int64_t> modification_time(const std::string_view path) noexcept {
    std::vector<char> buffer(4096U);
    if (path.empty() || (path.front() != '/') || (path.size() >= buffer.size()) ||
        (path.find('\0') != std::string_view::npos)) {
        return takt::Result<std::int64_t>::failure(takt::Status::kInvalidArgument);
    }
    std::copy(path.begin(), path.end(), buffer.begin());
    struct stat info{};
    if (::lstat(buffer.data(), &info) != 0) {
        return takt::Result<std::int64_t>::failure(takt::Status::kNotFound);
    }
    return takt::Result<std::int64_t>::success(std::int64_t{info.st_mtime});
}

}  // namespace house::platform
