#include "platform/process_files.hpp"

#include <dirent.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <limits>
#include <string>

#include "platform/proc.hpp"
#include "takt/containers/span.hpp"
#include "takt/protocol/text.hpp"

namespace house::platform {

namespace {

constexpr std::size_t kMaxSmallFileBytes{65536U};
/// /proc/stat has a line per core plus a few dozen: far under this on any machine.
constexpr std::size_t kMaxStatBytes{4194304U};
constexpr std::size_t kMaxLines{1048576U};
constexpr std::size_t kMaxLinkBytes{256U};
constexpr std::size_t kCpuFields{8U};
constexpr std::size_t kIdleField{3U};
constexpr std::size_t kIowaitField{4U};

[[nodiscard]] takt::Result<std::uint64_t> parse_u64(const std::string_view text) noexcept {
    return takt::parse_unsigned<std::uint64_t>(takt::Span<const char>{text.data(), text.size()});
}

[[nodiscard]] std::string_view next_line(std::string_view& rest) noexcept {
    const std::size_t end{std::min(rest.find('\n'), rest.size())};
    const std::string_view line{rest.substr(0U, end)};
    rest.remove_prefix(std::min(end + 1U, rest.size()));
    return line;
}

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

[[nodiscard]] bool is_core_line(const std::string_view word) noexcept {
    return (word.size() > 3U) && (word.substr(0U, 3U) == "cpu") &&
           std::all_of(word.begin() + 3, word.end(), [](const char c) noexcept { return (c >= '0') && (c <= '9'); });
}

}  // namespace

Expected<CpuTimes> parse_cpu_times(const std::string_view text) {
    CpuTimes times{};
    bool has_total{false};
    std::string_view rest{text};
    for (std::size_t line{0U}; (line < kMaxLines) && !rest.empty(); ++line) {
        std::string_view current{next_line(rest)};
        const std::string_view word{next_word(current)};
        if ((word == "cpu") && !has_total) {
            // Fields past the eighth (guest, guest_nice) are already counted in user and nice.
            for (std::size_t field{0U}; field < kCpuFields; ++field) {
                const takt::Result<std::uint64_t> value{parse_u64(next_word(current))};
                const std::uint64_t ticks{value.value_or(0U)};
                times.total += ticks;
                if ((field == kIdleField) || (field == kIowaitField)) {
                    times.idle += ticks;
                }
            }
            has_total = true;
        } else if (is_core_line(word)) {
            ++times.cores;
        } else {
            // intr, ctxt, btime, processes...: not needed.
        }
    }
    return has_total ? Expected<CpuTimes>::success(times) : Expected<CpuTimes>::failure(takt::Status::kInvalidArgument);
}

takt::Result<std::uint64_t> parse_open_files_limit(const std::string_view text) noexcept {
    constexpr std::string_view kName{"Max open files"};
    std::string_view rest{text};
    for (std::size_t line{0U}; (line < kMaxLines) && !rest.empty(); ++line) {
        std::string_view current{next_line(rest)};
        if (current.substr(0U, kName.size()) == kName) {
            current.remove_prefix(kName.size());
            const std::string_view soft{next_word(current)};
            if (soft == "unlimited") {
                return takt::Result<std::uint64_t>::success(std::numeric_limits<std::uint64_t>::max());
            }
            return parse_u64(soft);
        }
    }
    return takt::Result<std::uint64_t>::failure(takt::Status::kNotFound);
}

takt::Result<std::uint64_t> parse_socket_link(const std::string_view target) noexcept {
    constexpr std::string_view kPrefix{"socket:["};
    if ((target.size() <= (kPrefix.size() + 1U)) || (target.substr(0U, kPrefix.size()) != kPrefix) ||
        (target.back() != ']')) {
        return takt::Result<std::uint64_t>::failure(takt::Status::kNotFound);
    }
    return parse_u64(target.substr(kPrefix.size(), target.size() - kPrefix.size() - 1U));
}

Expected<CpuTimes> read_cpu_times(const SystemRoots& roots) {
    const Expected<std::string> text{read_kernel_text(roots.path("/proc/stat"), kMaxStatBytes)};
    return text.has_value() ? parse_cpu_times(text.value()) : Expected<CpuTimes>::failure(text.status());
}

takt::Result<std::uint64_t> read_open_files_limit(const SystemRoots& roots, const std::int32_t pid) {
    const Expected<std::string> text{
        read_kernel_text(roots.path("/proc/" + std::to_string(pid) + "/limits"), kMaxSmallFileBytes)};
    return text.has_value() ? parse_open_files_limit(text.value())
                            : takt::Result<std::uint64_t>::failure(text.status());
}

Expected<std::vector<std::uint64_t>> read_socket_inodes(const SystemRoots& roots, const std::int32_t pid,
                                                        const std::uint64_t limit) {
    using Inodes = std::vector<std::uint64_t>;
    const std::string folder{roots.path("/proc/" + std::to_string(pid) + "/fd")};
    DIR* const stream{::opendir(folder.c_str())};
    if (stream == nullptr) {
        return Expected<Inodes>::failure(status_of_errno(errno));
    }
    const int descriptor{::dirfd(stream)};
    if (descriptor < 0) {
        const int error{errno};
        static_cast<void>(::closedir(stream));  // the entries are read: a failed close changes nothing
        return Expected<Inodes>::failure(status_of_errno(error));
    }
    Inodes inodes{};
    std::uint64_t seen{0U};
    std::array<char, kMaxLinkBytes> buffer{};
    // The limit bounds the loop. readdir() is safe on a stream no other thread uses; this one is ours alone.
    for (const dirent* entry{::readdir(stream)};  // NOLINT(concurrency-mt-unsafe): own stream
         (entry != nullptr) && (seen < limit);
         entry = ::readdir(stream)) {  // NOLINT(concurrency-mt-unsafe): own stream
        const std::string_view name{static_cast<const char*>(entry->d_name)};
        if ((name == ".") || (name == "..")) {
            continue;
        }
        ++seen;
        const ssize_t size{::readlinkat(descriptor, entry->d_name, buffer.data(), buffer.size())};
        if ((size > 0) && (static_cast<std::size_t>(size) < buffer.size())) {
            const takt::Result<std::uint64_t> inode{
                parse_socket_link(std::string_view{buffer.data(), static_cast<std::size_t>(size)})};
            if (inode.has_value()) {
                inodes.push_back(inode.value());
            }
        }
    }
    static_cast<void>(::closedir(stream));  // the entries are read: a failed close changes nothing
    std::sort(inodes.begin(), inodes.end());
    inodes.erase(std::unique(inodes.begin(), inodes.end()), inodes.end());
    return Expected<Inodes>::success(std::move(inodes));
}

}  // namespace house::platform
