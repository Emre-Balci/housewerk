#include "platform/fs_list.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <string>

#include "platform/expected.hpp"
#include "platform/fs_common.hpp"
#include "platform/paths.hpp"

namespace house::platform {

namespace {

[[nodiscard]] EntryKind kind_of(const struct stat& info) noexcept {
    EntryKind kind{EntryKind::kOther};
    if (S_ISDIR(info.st_mode)) {
        kind = EntryKind::kFolder;
    } else if (S_ISREG(info.st_mode)) {
        kind = EntryKind::kFile;
    } else if (S_ISLNK(info.st_mode)) {
        kind = EntryKind::kLink;
    } else {
        // A socket, FIFO or device: kOther.
    }
    return kind;
}

}  // namespace

takt::Status list_folder(const std::string_view path, const std::size_t max_entries,
                         std::vector<FolderEntry>& entries) {
    entries.clear();
    const Expected<std::string> normalized{normalize_path(path)};
    if (!normalized.has_value() || (normalized.value() != path) || path.empty() || (path.front() != '/')) {
        return takt::Status::kInvalidArgument;
    }
    const std::string folder{path};
    const int fd{::open(folder.c_str(), detail::kOpenFolderFlags)};
    if (fd < 0) {
        const int code{errno};
        return ((code == ENOENT) || (code == ENOTDIR) || (code == ELOOP)) ? takt::Status::kNotFound
                                                                          : takt::Status::kSystemError;
    }
    // fdopendir takes over the descriptor it is given: it gets a copy, and @p fd stays for the fstatat calls.
    const int copy{::fcntl(fd, F_DUPFD_CLOEXEC, 0)};
    DIR* const stream{(copy >= 0) ? ::fdopendir(copy) : nullptr};
    if (stream == nullptr) {
        if (copy >= 0) {
            static_cast<void>(::close(copy));  // nothing is lost when closing fails
        }
        static_cast<void>(::close(fd));  // nothing is lost when closing fails
        return takt::Status::kSystemError;
    }
    takt::Status status{takt::Status::kOk};
    // Bounded: the two dot entries, max_entries entries, and one more to know there were more.
    for (std::size_t reads{0U}; reads < (max_entries + 3U); ++reads) {
        // readdir() is safe on a stream no other thread uses (glibc and musl say so); this one is local.
        const struct dirent* const entry{::readdir(stream)};  // NOLINT(concurrency-mt-unsafe): own stream
        if (entry == nullptr) {
            break;
        }
        const std::string name{entry->d_name};
        if ((name == ".") || (name == "..")) {
            continue;
        }
        if (entries.size() >= max_entries) {
            status = takt::Status::kResourceLimit;
            break;
        }
        struct stat info{};
        if (::fstatat(fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
            continue;  // gone meanwhile
        }
        entries.push_back(FolderEntry{name, kind_of(info), std::int64_t{info.st_mtime}});
    }
    static_cast<void>(::closedir(stream));  // the entries are read: a failed close changes nothing
    static_cast<void>(::close(fd));         // nothing is lost when closing fails
    return status;
}

}  // namespace house::platform
