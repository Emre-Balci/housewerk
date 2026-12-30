#include "core/store/log.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <utility>

#include "core/clock.hpp"
#include "core/store/atomic_file.hpp"
#include "platform/output.hpp"

namespace house::core {

namespace {

constexpr const char* kLogName{"housewerk.log"};

[[nodiscard]] std::string rotated_name(const std::uint32_t number) {
    return std::string{kLogName} + "." + std::to_string(number);
}

/// Opens (or makes) the log file for appending, relative to @p folder.
[[nodiscard]] FileDescriptor open_log(const FileDescriptor& folder) {
    return FileDescriptor{::openat(folder.get(), kLogName,
                                   O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC,
                                   S_IRUSR | S_IWUSR)};
}

/// housewerk.log -> .1 -> .2 ... -> .<keep>; what was in .<keep> is dropped. Failures of single steps are ignored: a
/// missing file in the chain is normal, and a step that fails leaves the log growing, which is not harmful.
void rotate(const FileDescriptor& folder, const std::uint32_t keep) {
    if (keep == 0U) {
        static_cast<void>(::unlinkat(folder.get(), kLogName, 0));  // may be missing: see above
    } else {
        static_cast<void>(::unlinkat(folder.get(), rotated_name(keep).c_str(), 0));  // may be missing: see above
        // keep is at most Log::kMaxKeep, so this loop is bounded.
        for (std::uint32_t number{keep - 1U}; number >= 1U; --number) {
            const std::string from{rotated_name(number)};
            const std::string to{rotated_name(number + 1U)};
            // May be missing: see above.
            static_cast<void>(::renameat(folder.get(), from.c_str(), folder.get(), to.c_str()));
        }
        // May be missing: see above.
        static_cast<void>(::renameat(folder.get(), kLogName, folder.get(), rotated_name(1U).c_str()));
    }
}

}  // namespace

std::string_view log_level_name(const LogLevel level) noexcept {
    std::string_view name{"info"};
    switch (level) {
        case LogLevel::kDebug:
            name = "debug";
            break;
        case LogLevel::kInfo:
            name = "info";
            break;
        case LogLevel::kWarning:
            name = "warning";
            break;
        case LogLevel::kError:
            name = "error";
            break;
    }
    return name;
}

Log::Log(std::string folder, const std::size_t max_bytes, const std::uint32_t keep)
    : folder_{std::move(folder)}, max_bytes_{max_bytes}, keep_{std::min(keep, kMaxKeep)} {}

void Log::write(const LogLevel level, const std::string_view message) {
    std::string line{format_utc(wall_now())};
    line += ' ';
    line += log_level_name(level);
    line += ' ';
    const std::string_view kept{message.substr(0U, std::min(message.size(), kMaxMessageBytes))};
    for (const char character : kept) {
        line += ((character == '\n') || (character == '\r')) ? ' ' : character;
    }
    line += '\n';
    const std::scoped_lock lock{mutex_};
    if (!append(line)) {
        failures_.fetch_add(1U);
    }
}

bool Log::append(const std::string_view line) {
    bool written{false};
    Expected<FileDescriptor> opened{open_folder(folder_, true)};
    if (opened.has_value()) {
        const FileDescriptor folder{opened.take()};
        FileDescriptor file{open_log(folder)};
        struct stat info{};
        if (file.valid() && (::fstat(file.get(), &info) == 0) && (info.st_size > 0) &&
            ((static_cast<std::uint64_t>(info.st_size) + line.size()) > max_bytes_)) {
            file = FileDescriptor{};
            rotate(folder, keep_);
            file = open_log(folder);
        }
        written = file.valid() && takt::is_ok(platform::write_all(file.get(), line));
    }
    return written;
}

}  // namespace house::core
