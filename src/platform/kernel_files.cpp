#include "platform/kernel_files.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>

#include "platform/proc.hpp"
#include "takt/containers/span.hpp"
#include "takt/protocol/text.hpp"

namespace house::platform {

namespace {

constexpr std::size_t kMaxSmallFileBytes{65536U};
/// smaps_rollup is a few hundred bytes; memory.stat about 2 KiB.
constexpr std::size_t kMaxStatLines{4096U};
/// More zram devices than anyone configures (the module's own limit is 32 by default).
constexpr std::size_t kMaxZramDevices{256U};
constexpr std::size_t kMaxBlockEntries{65536U};
constexpr std::size_t kMaxControlValue{64U};
/// A write interrupted by a signal is tried again, at most this often.
constexpr std::size_t kMaxWriteAttempts{8U};
constexpr std::uint64_t kBytesPerKilobyte{1024U};
constexpr std::string_view kCgroupRoot{"/sys/fs/cgroup"};
constexpr std::string_view kReclaimFile{"/memory.reclaim"};

[[nodiscard]] takt::Span<const char> span_of(const std::string_view text) noexcept {
    return takt::Span<const char>{text.data(), text.size()};
}

[[nodiscard]] std::string_view trimmed(const std::string_view text) noexcept {
    const takt::Span<const char> result{takt::trim(span_of(text))};
    return std::string_view{result.data(), result.size()};
}

[[nodiscard]] takt::Result<std::uint64_t> parse_u64(const std::string_view text) noexcept {
    return takt::parse_unsigned<std::uint64_t>(span_of(text));
}

/// Splits off the next line of @p rest (without its newline). Each call consumes at least one character.
[[nodiscard]] std::string_view next_line(std::string_view& rest) noexcept {
    const std::size_t end{std::min(rest.find('\n'), rest.size())};
    const std::string_view line{rest.substr(0U, end)};
    rest.remove_prefix(std::min(end + 1U, rest.size()));
    return line;
}

/// Splits off the next white-space separated word of @p rest; empty when there is none.
[[nodiscard]] std::string_view next_word(std::string_view& rest) noexcept {
    std::size_t begin{0U};
    while ((begin < rest.size()) && takt::is_space(rest[begin])) {
        ++begin;
    }
    std::size_t end{begin};
    while ((end < rest.size()) && !takt::is_space(rest[end])) {
        ++end;
    }
    const std::string_view word{rest.substr(begin, end - begin)};
    rest.remove_prefix(end);
    return word;
}

[[nodiscard]] bool is_zram_name(const std::string_view name) noexcept {
    constexpr std::string_view kPrefix{"zram"};
    if ((name.size() <= kPrefix.size()) || (name.substr(0U, kPrefix.size()) != kPrefix)) {
        return false;
    }
    const std::string_view number{name.substr(kPrefix.size())};
    return std::all_of(number.begin(), number.end(), [](const char c) noexcept { return (c >= '0') && (c <= '9'); });
}

[[nodiscard]] takt::Result<std::uint64_t> read_number(const std::string& path) {
    const Expected<std::string> text{read_kernel_text(path, kMaxSmallFileBytes)};
    if (!text.has_value()) {
        return takt::Result<std::uint64_t>::failure(text.status());
    }
    std::string_view rest{text.value()};
    return parse_u64(trimmed(next_line(rest)));
}

/// @return whether @p absolute is a memory.reclaim file of a cgroup: /sys/fs/cgroup[/path]/memory.reclaim.
[[nodiscard]] bool is_reclaim_file(const std::string_view absolute) noexcept {
    if ((absolute.size() < (kCgroupRoot.size() + kReclaimFile.size())) ||
        (absolute.substr(0U, kCgroupRoot.size()) != kCgroupRoot) ||
        (absolute.substr(absolute.size() - kReclaimFile.size()) != kReclaimFile)) {
        return false;
    }
    const std::string_view middle{
        absolute.substr(kCgroupRoot.size(), absolute.size() - kCgroupRoot.size() - kReclaimFile.size())};
    // Either nothing (the root cgroup) or "/a/b": no empty, "." or ".." component.
    bool good{middle.empty() || (middle.front() == '/')};
    std::size_t start{1U};
    for (std::size_t pass{0U}; good && !middle.empty() && (pass <= middle.size()) && (start <= middle.size()); ++pass) {
        std::size_t end{middle.find('/', start)};
        if (end == std::string_view::npos) {
            end = middle.size();
        }
        const std::string_view component{middle.substr(start, end - start)};
        good = !component.empty() && (component != ".") && (component != "..");
        start = end + 1U;
    }
    return good;
}

[[nodiscard]] bool is_control_file(const std::string_view absolute) noexcept {
    return (absolute == "/proc/sys/vm/drop_caches") || (absolute == "/proc/sys/vm/compact_memory") ||
           is_reclaim_file(absolute);
}

[[nodiscard]] bool is_control_value(const std::string_view value) noexcept {
    return !value.empty() && (value.size() <= kMaxControlValue) &&
           std::all_of(value.begin(), value.end(), [](const char c) noexcept {
               return ((c >= '0') && (c <= '9')) || ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) ||
                      (c == '=') || (c == ' ');
           });
}

}  // namespace

bool parse_zram_mm_stat(const std::string_view text, ZramDevice& device) noexcept {
    std::string_view rest{text};
    const takt::Result<std::uint64_t> original{parse_u64(next_word(rest))};
    const takt::Result<std::uint64_t> compressed{parse_u64(next_word(rest))};
    const takt::Result<std::uint64_t> used{parse_u64(next_word(rest))};
    const bool good{original.has_value() && compressed.has_value() && used.has_value()};
    if (good) {
        device.original_bytes = original.value();
        device.compressed_bytes = compressed.value();
        device.memory_used = used.value();
    }
    return good;
}

takt::Result<std::uint64_t> parse_pss(const std::string_view text) noexcept {
    std::string_view rest{text};
    for (std::size_t line{0U}; (line < kMaxStatLines) && !rest.empty(); ++line) {
        std::string_view current{next_line(rest)};
        if (next_word(current) == "Pss:") {
            const takt::Result<std::uint64_t> kilobytes{parse_u64(next_word(current))};
            return kilobytes.has_value() ? takt::Result<std::uint64_t>::success(kilobytes.value() * kBytesPerKilobyte)
                                         : takt::Result<std::uint64_t>::failure(takt::Status::kInvalidArgument);
        }
    }
    return takt::Result<std::uint64_t>::failure(takt::Status::kNotFound);
}

std::vector<std::pair<std::string, std::uint64_t>> parse_flat_keyed(const std::string_view text) {
    std::vector<std::pair<std::string, std::uint64_t>> values{};
    std::string_view rest{text};
    for (std::size_t line{0U}; (line < kMaxStatLines) && !rest.empty(); ++line) {
        std::string_view current{next_line(rest)};
        const std::string_view key{next_word(current)};
        const takt::Result<std::uint64_t> value{parse_u64(next_word(current))};
        if (!key.empty() && value.has_value()) {
            values.emplace_back(std::string{key}, value.value());
        }
    }
    return values;
}

std::vector<ZramDevice> read_zram_devices(const SystemRoots& roots) {
    std::vector<ZramDevice> devices{};
    const std::string folder{roots.path("/sys/block")};
    DIR* const stream{::opendir(folder.c_str())};
    if (stream == nullptr) {
        return devices;
    }
    std::vector<std::string> names{};
    std::size_t seen{0U};
    // readdir() is safe on a stream no other thread uses (glibc and musl say so); this one is ours alone.
    for (const dirent* entry{::readdir(stream)};  // NOLINT(concurrency-mt-unsafe): own stream, see above
         (entry != nullptr) && (seen < kMaxBlockEntries) && (names.size() < kMaxZramDevices);
         entry = ::readdir(stream)) {  // NOLINT(concurrency-mt-unsafe): own stream, see above
        ++seen;
        const std::string_view name{static_cast<const char*>(entry->d_name)};
        if (is_zram_name(name)) {
            names.emplace_back(name);
        }
    }
    static_cast<void>(::closedir(stream));  // the entries are read: a failed close changes nothing
    std::sort(names.begin(), names.end());
    for (const std::string& name : names) {
        ZramDevice device{};
        device.name = name;
        std::string base{folder};
        base += "/";
        base += name;
        base += "/";
        const takt::Result<std::uint64_t> size{read_number(base + "disksize")};
        const Expected<std::string> stat{read_kernel_text(base + "mm_stat", kMaxSmallFileBytes)};
        if (size.has_value() && (size.value() > 0U)) {
            device.disk_size = size.value();
            if (stat.has_value()) {
                // The figures stay 0 when it is not understood.
                static_cast<void>(parse_zram_mm_stat(stat.value(), device));
            }
            devices.push_back(std::move(device));
        }
    }
    return devices;
}

ZswapState read_zswap(const SystemRoots& roots) {
    ZswapState state{};
    const Expected<std::string> text{
        read_kernel_text(roots.path("/sys/module/zswap/parameters/enabled"), kMaxSmallFileBytes)};
    if (text.has_value()) {
        state.present = true;
        const std::string_view value{trimmed(text.value())};
        state.enabled = (value == "Y") || (value == "1");
    }
    return state;
}

takt::Result<std::uint64_t> read_process_pss(const SystemRoots& roots, const std::int32_t pid) {
    std::string path{roots.path("/proc/")};
    path += std::to_string(pid);
    path += "/smaps_rollup";
    const Expected<std::string> text{read_kernel_text(path, kMaxSmallFileBytes)};
    return text.has_value() ? parse_pss(text.value()) : takt::Result<std::uint64_t>::failure(text.status());
}

Expected<std::vector<std::pair<std::string, std::uint64_t>>> read_cgroup_memory_stat(
    const SystemRoots& roots, const std::string_view cgroup_path) {
    using Values = std::vector<std::pair<std::string, std::uint64_t>>;
    std::string absolute{kCgroupRoot};
    if (cgroup_path != "/") {
        absolute += cgroup_path;
    }
    // The same check as a reclaim file: a cgroup path without "..", "." or empty components.
    if (cgroup_path.empty() || (cgroup_path.find('\0') != std::string_view::npos) ||
        !is_reclaim_file(absolute + std::string{kReclaimFile})) {
        return Expected<Values>::failure(takt::Status::kInvalidArgument);
    }
    const Expected<std::string> text{read_kernel_text(roots.path(absolute + "/memory.stat"), kMaxSmallFileBytes)};
    return text.has_value() ? Expected<Values>::success(parse_flat_keyed(text.value()))
                            : Expected<Values>::failure(text.status());
}

bool can_write_kernel_control(const SystemRoots& roots, const std::string_view absolute) {
    return is_control_file(absolute) && (::access(roots.path(absolute).c_str(), W_OK) == 0);
}

takt::Status write_kernel_control(const SystemRoots& roots, const std::string_view absolute,
                                  const std::string_view value) {
    if (!is_control_file(absolute) || !is_control_value(value)) {
        return takt::Status::kInvalidArgument;
    }
    const std::string path{roots.path(absolute)};
    const int descriptor{::open(path.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    if (descriptor < 0) {
        return status_of_errno(errno);
    }
    takt::Status status{takt::Status::kSystemError};
    for (std::size_t attempt{0U}; attempt < kMaxWriteAttempts; ++attempt) {
        const ssize_t written{::write(descriptor, value.data(), value.size())};
        const int error{errno};
        if (written == static_cast<ssize_t>(value.size())) {
            status = takt::Status::kOk;
            break;
        }
        if ((written < 0) && (error == EINTR)) {
            continue;
        }
        if ((written < 0) && (error == EAGAIN)) {
            status = takt::Status::kResourceLimit;
        } else {
            status = (written < 0) ? status_of_errno(error) : takt::Status::kSystemError;
        }
        break;
    }
    static_cast<void>(::close(descriptor));  // nothing is lost when closing fails
    return status;
}

}  // namespace house::platform
