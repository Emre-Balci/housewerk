#include "platform/proc.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <limits>
#include <utility>

#include "takt/containers/span.hpp"
#include "takt/protocol/text.hpp"

namespace house::platform {

namespace {

/// stat, status, io, meminfo, pressure and cgroup files are all far under 8 KiB; this leaves room to grow.
constexpr std::size_t kMaxSmallFileBytes{65536U};
/// cmdline and environ: 128 KiB, longer ones are cut.
constexpr std::size_t kMaxBlockBytes{131072U};
/// /proc/<pid>/maps: a browser has some thousands of lines of about 100 bytes.
constexpr std::size_t kMaxMapsBytes{std::size_t{8U} << 20U};
/// Lines of a maps file looked at: the bound of its loop, beyond what kMaxMapsBytes can hold.
constexpr std::size_t kMaxMapsLines{1U << 20U};
/// Linux's largest pid_max (2^22) bounds the number of processes.
constexpr std::size_t kMaxProcesses{4194304U};
/// Bounds the read loop (interrupted and short reads).
constexpr std::size_t kMaxReadAttempts{4096U};
/// PATH_MAX, for the exe link.
constexpr std::size_t kMaxLinkBytes{4096U};
/// The fields of /proc/<pid>/stat after comm, from state to rss.
constexpr std::size_t kStatFieldsAfterComm{22U};
constexpr std::uint64_t kBytesPerKilobyte{1024U};
constexpr std::string_view kDeletedSuffix{" (deleted)"};

[[nodiscard]] takt::Status status_from_errno(const int error) noexcept {
    takt::Status status{takt::Status::kSystemError};
    if ((error == ENOENT) || (error == ENOTDIR) || (error == ESRCH)) {
        status = takt::Status::kNotFound;
    } else if ((error == EACCES) || (error == EPERM)) {
        status = takt::Status::kPermissionDenied;
    } else if ((error == EOPNOTSUPP) || (error == ENOSYS)) {
        status = takt::Status::kNotSupported;
    } else {
        status = takt::Status::kSystemError;
    }
    return status;
}

/// Reads at most @p max_bytes of the file (more is cut, not an error). /proc files are regular and never block.
[[nodiscard]] Expected<std::string> read_limited(const std::string& path, const std::size_t max_bytes) {
    Expected<std::string> result{Expected<std::string>::failure(takt::Status::kSystemError)};
    const int descriptor{::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK)};
    if (descriptor < 0) {
        result = Expected<std::string>::failure(status_from_errno(errno));
    } else {
        std::string data(max_bytes, '\0');
        std::size_t total{0U};
        int error{0};
        bool finished{false};
        for (std::size_t attempt{0U}; (attempt < kMaxReadAttempts) && !finished && (total < max_bytes); ++attempt) {
            const ssize_t count{::read(descriptor, data.data() + total, max_bytes - total)};
            if (count > 0) {
                total += static_cast<std::size_t>(count);
            } else if ((count < 0) && (errno == EINTR)) {
                continue;
            } else {
                error = (count < 0) ? errno : 0;
                finished = true;
            }
        }
        static_cast<void>(::close(descriptor));  // nothing is lost when closing fails
        if (error != 0) {
            result = Expected<std::string>::failure(status_from_errno(error));
        } else {
            data.resize(total);
            result = Expected<std::string>::success(std::move(data));
        }
    }
    return result;
}

[[nodiscard]] std::string pid_path(const SystemRoots& roots, const std::int32_t pid, const std::string_view leaf) {
    std::string path{roots.path("/proc/")};
    path += std::to_string(pid);
    path += '/';
    path += leaf;
    return path;
}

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

/// Parses a decimal that may be negative; a negative value is clamped to 0 (a counter that went below zero).
[[nodiscard]] takt::Result<std::uint64_t> parse_clamped(const std::string_view text) noexcept {
    const bool negative{!text.empty() && (text.front() == '-')};
    const takt::Result<std::uint64_t> parsed{parse_u64(negative ? text.substr(1U) : text)};
    return (negative && parsed.has_value()) ? takt::Result<std::uint64_t>::success(0U) : parsed;
}

template <typename T>
[[nodiscard]] takt::Result<T> parse_narrow(const std::string_view text) noexcept {
    const takt::Result<std::uint64_t> parsed{parse_clamped(text)};
    takt::Result<T> result{takt::Result<T>::failure(takt::Status::kInvalidArgument)};
    if (parsed.has_value() && (parsed.value() <= static_cast<std::uint64_t>(std::numeric_limits<T>::max()))) {
        result = takt::Result<T>::success(static_cast<T>(parsed.value()));
    }
    return result;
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

/// A "Key:  value" line.
struct KeyValue final {
    std::string_view key;
    std::string_view value;
};

/// @return false when the line has no colon.
[[nodiscard]] bool split_key_value(const std::string_view line, KeyValue& out) noexcept {
    const std::size_t colon{line.find(':')};
    const bool found{colon != std::string_view::npos};
    if (found) {
        out.key = line.substr(0U, colon);
        out.value = trimmed(line.substr(colon + 1U));
    }
    return found;
}

/// Parses "123 kB" (or "123") to bytes. @return kInvalidArgument for a bad number, kOverflow when bytes overflow.
[[nodiscard]] takt::Result<std::uint64_t> parse_kilobytes(const std::string_view value) noexcept {
    std::string_view rest{value};
    const std::string_view number{next_word(rest)};
    const std::string_view unit{next_word(rest)};
    const takt::Result<std::uint64_t> parsed{parse_u64(number)};
    takt::Result<std::uint64_t> result{takt::Result<std::uint64_t>::failure(takt::Status::kInvalidArgument)};
    if (parsed.has_value() && (unit.empty() || (unit == "kB"))) {
        if (unit.empty()) {
            result = parsed;
        } else if (parsed.value() <= (std::numeric_limits<std::uint64_t>::max() / kBytesPerKilobyte)) {
            result = takt::Result<std::uint64_t>::success(parsed.value() * kBytesPerKilobyte);
        } else {
            result = takt::Result<std::uint64_t>::failure(takt::Status::kOverflow);
        }
    }
    return result;
}

/// Sets @p field from the kB value of @p entry when its key is @p name. @return false on a malformed matching value.
[[nodiscard]] bool take_kilobytes(const KeyValue& entry, const std::string_view name, std::uint64_t& field) noexcept {
    bool ok{true};
    if (entry.key == name) {
        const takt::Result<std::uint64_t> parsed{parse_kilobytes(entry.value)};
        ok = parsed.has_value();
        if (ok) {
            field = parsed.value();
        }
    }
    return ok;
}

[[nodiscard]] bool is_all_digits(const std::string_view text) noexcept {
    bool digits{!text.empty()};
    for (std::size_t index{0U}; digits && (index < text.size()); ++index) {
        digits = takt::is_decimal_digit(text[index]);
    }
    return digits;
}

/// "1.25" to 125, "0.5" to 50, "12" to 1200: percentages in hundredths, extra decimals dropped.
[[nodiscard]] takt::Result<std::uint32_t> parse_hundredths(const std::string_view text) noexcept {
    constexpr std::uint32_t kHundred{100U};
    const std::size_t dot{text.find('.')};
    const std::string_view whole{text.substr(0U, dot)};
    const std::string_view fraction{(dot == std::string_view::npos) ? std::string_view{} : text.substr(dot + 1U)};
    takt::Result<std::uint32_t> result{takt::Result<std::uint32_t>::failure(takt::Status::kInvalidArgument)};
    const takt::Result<std::uint32_t> integer{takt::parse_unsigned<std::uint32_t>(span_of(whole))};
    const bool fraction_ok{(dot == std::string_view::npos) || is_all_digits(fraction)};
    if (integer.has_value() && fraction_ok &&
        (integer.value() <= ((std::numeric_limits<std::uint32_t>::max() / kHundred) - 1U))) {
        std::uint32_t hundredths{integer.value() * kHundred};
        if (!fraction.empty()) {
            hundredths += static_cast<std::uint32_t>(fraction[0] - '0') * 10U;
        }
        if (fraction.size() > 1U) {
            hundredths += static_cast<std::uint32_t>(fraction[1] - '0');
        }
        result = takt::Result<std::uint32_t>::success(hundredths);
    }
    return result;
}

/// Reads "avg10=.. avg60=.. avg300=.. total=.." of one PSI line (after its "some"/"full" word).
[[nodiscard]] bool parse_pressure_line(std::string_view rest, std::uint32_t& avg10, std::uint32_t& avg60,
                                       std::uint32_t& avg300, std::uint64_t& total) noexcept {
    constexpr std::size_t kWordsPerLine{4U};
    bool seen_total{false};
    bool ok{true};
    for (std::size_t word_index{0U}; ok && (word_index < kWordsPerLine); ++word_index) {
        const std::string_view word{next_word(rest)};
        const std::size_t equals{word.find('=')};
        if (equals == std::string_view::npos) {
            ok = false;
        } else {
            const std::string_view name{word.substr(0U, equals)};
            const std::string_view value{word.substr(equals + 1U)};
            if (name == "total") {
                const takt::Result<std::uint64_t> parsed{parse_u64(value)};
                ok = parsed.has_value();
                total = parsed.value_or(0U);
                seen_total = ok;
            } else if ((name == "avg10") || (name == "avg60") || (name == "avg300")) {
                const takt::Result<std::uint32_t> parsed{parse_hundredths(value)};
                ok = parsed.has_value();
                std::uint32_t& target{(name == "avg300") ? avg300 : avg60};
                (name == "avg10" ? avg10 : target) = parsed.value_or(0U);
            } else {
                // An unknown word: newer kernels may add some.
            }
        }
    }
    return ok && seen_total;
}

[[nodiscard]] bool is_plain_name(const std::string_view name) noexcept {
    return !name.empty() && (name.find('/') == std::string_view::npos) && (name.find("..") == std::string_view::npos) &&
           (name.find('\0') == std::string_view::npos);
}

}  // namespace

Expected<ProcessStat> parse_process_stat(const std::string_view text) {
    Expected<ProcessStat> result{Expected<ProcessStat>::failure(takt::Status::kInvalidArgument)};
    // comm is in parentheses and may hold spaces and parentheses: it ends at the last ')' of the line.
    const std::size_t open{text.find('(')};
    const std::size_t close{text.rfind(')')};
    if ((open == std::string_view::npos) || (close == std::string_view::npos) || (close < open)) {
        return result;
    }
    const takt::Result<std::int32_t> pid{parse_narrow<std::int32_t>(trimmed(text.substr(0U, open)))};
    std::string_view rest{text.substr(close + 1U)};
    std::array<std::string_view, kStatFieldsAfterComm> fields{};
    bool complete{pid.has_value()};
    for (std::size_t index{0U}; complete && (index < kStatFieldsAfterComm); ++index) {
        fields[index] = next_word(rest);
        complete = !fields[index].empty();  // an empty word: the line is truncated
    }
    if (!complete) {
        return result;
    }
    const takt::Result<std::int32_t> ppid{parse_narrow<std::int32_t>(fields[1])};
    const takt::Result<std::int32_t> pgrp{parse_narrow<std::int32_t>(fields[2])};
    const takt::Result<std::int32_t> session{parse_narrow<std::int32_t>(fields[3])};
    const takt::Result<std::int32_t> tty{parse_narrow<std::int32_t>(fields[4])};
    const takt::Result<std::uint64_t> utime{parse_u64(fields[11])};
    const takt::Result<std::uint64_t> stime{parse_u64(fields[12])};
    const takt::Result<std::uint32_t> threads{parse_narrow<std::uint32_t>(fields[17])};
    const takt::Result<std::uint64_t> start{parse_u64(fields[19])};
    const takt::Result<std::uint64_t> vsize{parse_u64(fields[20])};
    const takt::Result<std::uint64_t> rss{parse_clamped(fields[21])};
    if ((fields[0].size() == 1U) && ppid.has_value() && pgrp.has_value() && session.has_value() && tty.has_value() &&
        utime.has_value() && stime.has_value() && threads.has_value() && start.has_value() && vsize.has_value() &&
        rss.has_value()) {
        ProcessStat stat{};
        stat.pid = pid.value();
        stat.comm = std::string{text.substr(open + 1U, close - open - 1U)};
        stat.state = fields[0][0];
        stat.ppid = ppid.value();
        stat.pgrp = pgrp.value();
        stat.session = session.value();
        stat.tty_nr = tty.value();
        stat.utime_ticks = utime.value();
        stat.stime_ticks = stime.value();
        stat.num_threads = threads.value();
        stat.start_time_ticks = start.value();
        stat.vsize_bytes = vsize.value();
        stat.rss_pages = rss.value();
        result = Expected<ProcessStat>::success(std::move(stat));
    }
    return result;
}

Expected<ProcessStatus> parse_process_status(const std::string_view text) {
    ProcessStatus status{};
    bool ok{true};
    bool has_name{false};
    std::string_view rest{text};
    // Each pass consumes one line of the text.
    while (ok && !rest.empty()) {
        KeyValue entry{};
        if (!split_key_value(next_line(rest), entry)) {
            continue;
        }
        if (entry.key == "Name") {
            status.name = std::string{entry.value};
            has_name = true;
        } else if (entry.key == "Uid") {
            std::string_view values{entry.value};
            const takt::Result<std::uint32_t> real{parse_narrow<std::uint32_t>(next_word(values))};
            const takt::Result<std::uint32_t> effective{parse_narrow<std::uint32_t>(next_word(values))};
            ok = real.has_value() && effective.has_value();
            status.real_uid = real.value_or(0U);
            status.effective_uid = effective.value_or(0U);
        } else if (entry.key == "Threads") {
            const takt::Result<std::uint32_t> threads{parse_narrow<std::uint32_t>(entry.value)};
            ok = threads.has_value();
            status.threads = threads.value_or(0U);
        } else if (entry.key == "TracerPid") {
            const takt::Result<std::int32_t> tracer{parse_narrow<std::int32_t>(entry.value)};
            ok = tracer.has_value();
            status.tracer_pid = tracer.value_or(0);
        } else {
            ok = take_kilobytes(entry, "VmRSS", status.vm_rss_bytes) &&
                 take_kilobytes(entry, "RssAnon", status.rss_anon_bytes) &&
                 take_kilobytes(entry, "RssFile", status.rss_file_bytes) &&
                 take_kilobytes(entry, "RssShmem", status.rss_shmem_bytes) &&
                 take_kilobytes(entry, "VmSwap", status.vm_swap_bytes);
        }
    }
    return (ok && has_name) ? Expected<ProcessStatus>::success(std::move(status))
                            : Expected<ProcessStatus>::failure(takt::Status::kInvalidArgument);
}

takt::Result<ProcessIo> parse_process_io(const std::string_view text) noexcept {
    constexpr std::size_t kFieldCount{4U};
    ProcessIo io{};
    std::size_t found{0U};
    bool ok{true};
    std::string_view rest{text};
    while (ok && !rest.empty()) {
        KeyValue entry{};
        if (!split_key_value(next_line(rest), entry)) {
            continue;
        }
        std::uint64_t* target{nullptr};
        if (entry.key == "rchar") {
            target = &io.rchar;
        } else if (entry.key == "wchar") {
            target = &io.wchar;
        } else if (entry.key == "read_bytes") {
            target = &io.read_bytes;
        } else if (entry.key == "write_bytes") {
            target = &io.write_bytes;
        } else {
            continue;
        }
        const takt::Result<std::uint64_t> parsed{parse_u64(entry.value)};
        ok = parsed.has_value();
        *target = parsed.value_or(0U);
        ++found;
    }
    return (ok && (found == kFieldCount)) ? takt::Result<ProcessIo>::success(io)
                                          : takt::Result<ProcessIo>::failure(takt::Status::kInvalidArgument);
}

takt::Result<MemInfo> parse_meminfo(const std::string_view text) noexcept {
    MemInfo info{};
    bool ok{true};
    bool has_total{false};
    std::string_view rest{text};
    while (ok && !rest.empty()) {
        KeyValue entry{};
        if (!split_key_value(next_line(rest), entry)) {
            continue;
        }
        has_total = has_total || (entry.key == "MemTotal");
        info.has_available = info.has_available || (entry.key == "MemAvailable");
        info.has_zswap = info.has_zswap || (entry.key == "Zswap");
        ok = take_kilobytes(entry, "MemTotal", info.total) && take_kilobytes(entry, "MemFree", info.free) &&
             take_kilobytes(entry, "MemAvailable", info.available) && take_kilobytes(entry, "Buffers", info.buffers) &&
             take_kilobytes(entry, "Cached", info.cached) && take_kilobytes(entry, "SwapTotal", info.swap_total) &&
             take_kilobytes(entry, "SwapFree", info.swap_free) && take_kilobytes(entry, "Dirty", info.dirty) &&
             take_kilobytes(entry, "Shmem", info.shmem) && take_kilobytes(entry, "SReclaimable", info.sreclaimable) &&
             take_kilobytes(entry, "Committed_AS", info.committed_as) &&
             take_kilobytes(entry, "CommitLimit", info.commit_limit) && take_kilobytes(entry, "Zswap", info.zswap) &&
             take_kilobytes(entry, "Zswapped", info.zswapped);
    }
    return (ok && has_total) ? takt::Result<MemInfo>::success(info)
                             : takt::Result<MemInfo>::failure(takt::Status::kInvalidArgument);
}

takt::Result<Pressure> parse_pressure(const std::string_view text) noexcept {
    Pressure pressure{};
    bool ok{true};
    bool has_some{false};
    std::string_view rest{text};
    while (ok && !rest.empty()) {
        std::string_view line{next_line(rest)};
        const std::string_view kind{next_word(line)};
        if (kind == "some") {
            ok = !has_some && parse_pressure_line(line, pressure.some_avg10, pressure.some_avg60, pressure.some_avg300,
                                                  pressure.some_total_us);
            has_some = ok;
        } else if (kind == "full") {
            ok = !pressure.has_full && parse_pressure_line(line, pressure.full_avg10, pressure.full_avg60,
                                                           pressure.full_avg300, pressure.full_total_us);
            pressure.has_full = ok;
        } else {
            ok = kind.empty();  // a blank line is fine, anything else is not PSI
        }
    }
    return (ok && has_some) ? takt::Result<Pressure>::success(pressure)
                            : takt::Result<Pressure>::failure(takt::Status::kInvalidArgument);
}

Expected<std::string> parse_cgroup_path(const std::string_view text) {
    Expected<std::string> result{Expected<std::string>::failure(takt::Status::kNotFound)};
    std::string_view rest{text};
    bool done{false};
    while (!done && !rest.empty()) {
        const std::string_view line{next_line(rest)};
        // Hierarchy 0 with no controllers is the unified (v2) one; v1 lines are "N:controllers:path".
        if (line.substr(0U, 3U) == "0::") {
            const std::string_view path{line.substr(3U)};
            if (!path.empty() && (path.front() == '/')) {
                result = Expected<std::string>::success(std::string{path});
            } else {
                result = Expected<std::string>::failure(takt::Status::kInvalidArgument);
            }
            done = true;
        }
    }
    return result;
}

Expected<std::string> parse_unit_cgroup_path(const std::string_view text) {
    Expected<std::string> unified{parse_cgroup_path(text)};
    if (unified.has_value() || (unified.status() != takt::Status::kNotFound)) {
        return unified;
    }
    Expected<std::string> result{Expected<std::string>::failure(takt::Status::kNotFound)};
    std::string_view rest{text};
    bool done{false};
    while (!done && !rest.empty()) {
        const std::string_view line{next_line(rest)};
        // cgroup v1: "1:name=systemd:/system.slice/nginx.service".
        const std::size_t first{line.find(':')};
        const std::size_t second{(first == std::string_view::npos) ? first : line.find(':', first + 1U)};
        if ((second != std::string_view::npos) && (line.substr(first + 1U, second - first - 1U) == "name=systemd")) {
            const std::string_view path{line.substr(second + 1U)};
            result = (!path.empty() && (path.front() == '/'))
                         ? Expected<std::string>::success(std::string{path})
                         : Expected<std::string>::failure(takt::Status::kInvalidArgument);
            done = true;
        }
    }
    return result;
}

std::vector<DeletedMapping> parse_deleted_mappings(const std::string_view text, const std::size_t max_files) {
    std::vector<DeletedMapping> files{};
    std::string_view rest{text};
    for (std::size_t count{0U}; !rest.empty() && (count < kMaxMapsLines); ++count) {
        std::string_view line{next_line(rest)};
        // "address perms offset dev inode path": the path is what follows the fifth word, and may hold spaces.
        const std::string_view address{next_word(line)};
        const std::string_view perms{next_word(line)};
        static_cast<void>(next_word(line));  // the offset and the device are not needed
        static_cast<void>(next_word(line));  // the offset and the device are not needed
        const std::string_view inode{next_word(line)};
        const std::string_view path{trimmed(line)};
        const bool deleted{(path.size() > kDeletedSuffix.size()) &&
                           (path.substr(path.size() - kDeletedSuffix.size()) == kDeletedSuffix)};
        if (address.empty() || (inode == "0") || !deleted || (path.front() != '/')) {
            continue;  // not a file (anonymous, [heap], [stack]...), or one that is still there
        }
        const std::string_view name{path.substr(0U, path.size() - kDeletedSuffix.size())};
        const bool executable{perms.find('x') != std::string_view::npos};
        bool seen{false};
        for (DeletedMapping& file : files) {
            if (file.path == name) {
                file.executable = file.executable || executable;
                seen = true;
            }
        }
        if (!seen && (files.size() < max_files)) {
            files.push_back(DeletedMapping{std::string{name}, executable});
        }
    }
    return files;
}

std::vector<std::string> parse_cmdline(const std::string_view text) {
    std::vector<std::string> arguments{};
    std::size_t index{0U};
    // Each pass consumes one argument and its terminator.
    while (index < text.size()) {
        const std::size_t end{std::min(text.find('\0', index), text.size())};
        arguments.emplace_back(text.substr(index, end - index));
        index = end + 1U;
    }
    return arguments;
}

Variables parse_environ(const std::string_view text) {
    Variables variables{};
    for (const std::string& entry : parse_cmdline(text)) {
        const std::size_t equals{entry.find('=')};
        if ((equals != std::string::npos) && (equals > 0U)) {
            variables.emplace(entry.substr(0U, equals), entry.substr(equals + 1U));
        }
    }
    return variables;
}

Expected<ProcessExe> parse_exe_link(const std::string_view target) {
    ProcessExe exe{};
    exe.path = std::string{target};
    if ((target.size() >= kDeletedSuffix.size()) &&
        (target.substr(target.size() - kDeletedSuffix.size()) == kDeletedSuffix)) {
        exe.deleted = true;
        exe.path.resize(target.size() - kDeletedSuffix.size());
    }
    return exe.path.empty() ? Expected<ProcessExe>::failure(takt::Status::kInvalidArgument)
                            : Expected<ProcessExe>::success(std::move(exe));
}

Expected<std::vector<std::int32_t>> list_processes(const SystemRoots& roots) {
    Expected<std::vector<std::int32_t>> result{
        Expected<std::vector<std::int32_t>>::failure(takt::Status::kSystemError)};
    const std::string folder{roots.path("/proc")};
    DIR* const stream{::opendir(folder.c_str())};
    if (stream == nullptr) {
        result = Expected<std::vector<std::int32_t>>::failure(status_from_errno(errno));
    } else {
        std::vector<std::int32_t> pids{};
        // readdir() is safe on a stream no other thread uses (glibc and musl say so); this one is ours alone.
        for (const dirent* entry{::readdir(stream)};  // NOLINT(concurrency-mt-unsafe): own stream, see above
             (entry != nullptr) && (pids.size() < kMaxProcesses);
             entry = ::readdir(stream)) {  // NOLINT(concurrency-mt-unsafe): own stream, see above
            const std::string_view name{static_cast<const char*>(entry->d_name)};
            const takt::Result<std::int32_t> pid{parse_narrow<std::int32_t>(name)};
            if (is_all_digits(name) && pid.has_value() && (pid.value() > 0)) {
                pids.push_back(pid.value());
            }
        }
        static_cast<void>(::closedir(stream));  // the entries are read: a failed close changes nothing
        std::sort(pids.begin(), pids.end());
        result = Expected<std::vector<std::int32_t>>::success(std::move(pids));
    }
    return result;
}

Expected<ProcessStat> read_process_stat(const SystemRoots& roots, const std::int32_t pid) {
    const Expected<std::string> text{read_limited(pid_path(roots, pid, "stat"), kMaxSmallFileBytes)};
    return text.has_value() ? parse_process_stat(text.value()) : Expected<ProcessStat>::failure(text.status());
}

Expected<ProcessStatus> read_process_status(const SystemRoots& roots, const std::int32_t pid) {
    const Expected<std::string> text{read_limited(pid_path(roots, pid, "status"), kMaxSmallFileBytes)};
    return text.has_value() ? parse_process_status(text.value()) : Expected<ProcessStatus>::failure(text.status());
}

takt::Result<ProcessIo> read_process_io(const SystemRoots& roots, const std::int32_t pid) {
    const Expected<std::string> text{read_limited(pid_path(roots, pid, "io"), kMaxSmallFileBytes)};
    return text.has_value() ? parse_process_io(text.value()) : takt::Result<ProcessIo>::failure(text.status());
}

takt::Result<std::uint64_t> count_open_files(const SystemRoots& roots, const std::int32_t pid,
                                             const std::uint64_t limit) {
    takt::Result<std::uint64_t> result{takt::Result<std::uint64_t>::failure(takt::Status::kSystemError)};
    const std::string folder{pid_path(roots, pid, "fd")};
    DIR* const stream{::opendir(folder.c_str())};
    if (stream == nullptr) {
        result = takt::Result<std::uint64_t>::failure(status_from_errno(errno));
    } else {
        std::uint64_t count{0U};
        // The limit bounds the loop; so does the kernel's descriptor limit. readdir(): own stream, as above.
        for (const dirent* entry{::readdir(stream)};  // NOLINT(concurrency-mt-unsafe): own stream
             (entry != nullptr) && (count < limit);
             entry = ::readdir(stream)) {  // NOLINT(concurrency-mt-unsafe): own stream
            const std::string_view name{static_cast<const char*>(entry->d_name)};
            if ((name != ".") && (name != "..")) {
                ++count;
            }
        }
        static_cast<void>(::closedir(stream));  // the entries are read: a failed close changes nothing
        result = takt::Result<std::uint64_t>::success(count);
    }
    return result;
}

Expected<ProcessExe> read_exe(const SystemRoots& roots, const std::int32_t pid) {
    const std::string link{pid_path(roots, pid, "exe")};
    std::string buffer(kMaxLinkBytes, '\0');
    const ssize_t length{::readlink(link.c_str(), buffer.data(), buffer.size())};
    Expected<ProcessExe> result{Expected<ProcessExe>::failure(takt::Status::kSystemError)};
    if (length < 0) {
        result = Expected<ProcessExe>::failure(status_from_errno(errno));
    } else if (static_cast<std::size_t>(length) >= buffer.size()) {
        result = Expected<ProcessExe>::failure(takt::Status::kOutOfRange);
    } else {
        result = parse_exe_link(std::string_view{buffer.data(), static_cast<std::size_t>(length)});
    }
    return result;
}

Expected<std::vector<std::string>> read_cmdline(const SystemRoots& roots, const std::int32_t pid) {
    const Expected<std::string> text{read_limited(pid_path(roots, pid, "cmdline"), kMaxBlockBytes)};
    return text.has_value() ? Expected<std::vector<std::string>>::success(parse_cmdline(text.value()))
                            : Expected<std::vector<std::string>>::failure(text.status());
}

Expected<Variables> read_environ(const SystemRoots& roots, const std::int32_t pid) {
    const Expected<std::string> text{read_limited(pid_path(roots, pid, "environ"), kMaxBlockBytes)};
    return text.has_value() ? Expected<Variables>::success(parse_environ(text.value()))
                            : Expected<Variables>::failure(text.status());
}

takt::Result<MemInfo> read_meminfo(const SystemRoots& roots) {
    const Expected<std::string> text{read_limited(roots.path("/proc/meminfo"), kMaxSmallFileBytes)};
    return text.has_value() ? parse_meminfo(text.value()) : takt::Result<MemInfo>::failure(text.status());
}

takt::Result<Pressure> read_pressure(const SystemRoots& roots, const std::string_view resource) {
    takt::Result<Pressure> result{takt::Result<Pressure>::failure(takt::Status::kInvalidArgument)};
    if ((resource == "memory") || (resource == "cpu") || (resource == "io")) {
        std::string path{roots.path("/proc/pressure/")};
        path += resource;
        const Expected<std::string> text{read_limited(path, kMaxSmallFileBytes)};
        if (text.has_value()) {
            result = parse_pressure(text.value());
        } else {
            // A kernel with PSI switched off (psi=0) fails the read with EOPNOTSUPP: the same as absent.
            const bool absent{text.status() == takt::Status::kNotSupported};
            result = takt::Result<Pressure>::failure(absent ? takt::Status::kNotFound : text.status());
        }
    }
    return result;
}

Expected<std::string> read_cgroup_path(const SystemRoots& roots, const std::int32_t pid) {
    const Expected<std::string> text{read_limited(pid_path(roots, pid, "cgroup"), kMaxSmallFileBytes)};
    return text.has_value() ? parse_cgroup_path(text.value()) : Expected<std::string>::failure(text.status());
}

Expected<std::string> read_unit_cgroup_path(const SystemRoots& roots, const std::int32_t pid) {
    const Expected<std::string> text{read_limited(pid_path(roots, pid, "cgroup"), kMaxSmallFileBytes)};
    return text.has_value() ? parse_unit_cgroup_path(text.value()) : Expected<std::string>::failure(text.status());
}

Expected<std::vector<DeletedMapping>> read_deleted_mappings(const SystemRoots& roots, const std::int32_t pid,
                                                            const std::size_t max_files) {
    const Expected<std::string> text{read_limited(pid_path(roots, pid, "maps"), kMaxMapsBytes)};
    return text.has_value()
               ? Expected<std::vector<DeletedMapping>>::success(parse_deleted_mappings(text.value(), max_files))
               : Expected<std::vector<DeletedMapping>>::failure(text.status());
}

takt::Result<std::uint64_t> read_cgroup_value(const SystemRoots& roots, const std::string_view cgroup_path,
                                              const std::string_view file) {
    takt::Result<std::uint64_t> result{takt::Result<std::uint64_t>::failure(takt::Status::kInvalidArgument)};
    const bool path_ok{!cgroup_path.empty() && (cgroup_path.front() == '/') &&
                       (cgroup_path.find("..") == std::string_view::npos) &&
                       (cgroup_path.find('\0') == std::string_view::npos)};
    if (path_ok && is_plain_name(file)) {
        std::string path{roots.path("/sys/fs/cgroup")};
        if (cgroup_path != "/") {
            path += cgroup_path;
        }
        path += '/';
        path += file;
        const Expected<std::string> text{read_limited(path, kMaxSmallFileBytes)};
        if (text.has_value()) {
            std::string_view rest{text.value()};
            const std::string_view first{trimmed(next_line(rest))};
            result = (first == "max") ? takt::Result<std::uint64_t>::success(std::numeric_limits<std::uint64_t>::max())
                                      : parse_u64(first);
        } else {
            result = takt::Result<std::uint64_t>::failure(text.status());
        }
    }
    return result;
}

Expected<std::string> read_kernel_text(const std::string& path, const std::size_t max_bytes) {
    return read_limited(path, max_bytes);
}

takt::Status status_of_errno(const int error) noexcept {
    return status_from_errno(error);
}

takt::Result<std::uint64_t> clock_ticks_per_second() noexcept {
    const long ticks{::sysconf(_SC_CLK_TCK)};
    return (ticks > 0) ? takt::Result<std::uint64_t>::success(static_cast<std::uint64_t>(ticks))
                       : takt::Result<std::uint64_t>::failure(takt::Status::kSystemError);
}

takt::Result<std::uint64_t> page_size() noexcept {
    const long bytes{::sysconf(_SC_PAGESIZE)};
    return (bytes > 0) ? takt::Result<std::uint64_t>::success(static_cast<std::uint64_t>(bytes))
                       : takt::Result<std::uint64_t>::failure(takt::Status::kSystemError);
}

}  // namespace house::platform
