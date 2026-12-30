#include "platform/net_files.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstring>
#include <utility>

#include "platform/proc.hpp"
#include "takt/protocol/text.hpp"

namespace house::platform {

namespace {

/// /proc/net/dev holds about 200 bytes per interface.
constexpr std::size_t kMaxNetDevBytes{kMaxInterfaces * 256U};
constexpr std::size_t kMaxOperstateBytes{64U};
constexpr std::size_t kMaxUtmpBytes{kMaxUtmpRecords * kUtmpRecordBytes};
constexpr std::size_t kMaxReadAttempts{4096U};
constexpr std::size_t kNetDevFields{16U};
constexpr std::size_t kNetDevHeaderLines{2U};
/// The longest interface name the kernel allows (IFNAMSIZ - 1).
constexpr std::size_t kMaxInterfaceName{15U};

/// glibc's struct utmp, field by field (bits/utmp.h).
constexpr std::size_t kUtType{0U};
constexpr std::size_t kUtPid{4U};
constexpr std::size_t kUtLine{8U};
constexpr std::size_t kUtLineBytes{32U};
constexpr std::size_t kUtUser{44U};
constexpr std::size_t kUtUserBytes{32U};
constexpr std::size_t kUtHost{76U};
constexpr std::size_t kUtHostBytes{256U};
constexpr std::size_t kUtSeconds{340U};
constexpr std::int16_t kUserProcess{7};

[[nodiscard]] takt::Span<const char> span_of(const std::string_view text) noexcept {
    return takt::Span<const char>{text.data(), text.size()};
}

/// The words of @p text separated by spaces and tabs, at most @p limit of them.
[[nodiscard]] std::vector<std::string_view> words(const std::string_view text, const std::size_t limit) {
    std::vector<std::string_view> result{};
    std::size_t start{0U};
    for (std::size_t round{0U}; (round <= text.size()) && (result.size() < limit); ++round) {
        start = text.find_first_not_of(" \t", start);
        if (start == std::string_view::npos) {
            break;
        }
        const std::size_t end{std::min(text.find_first_of(" \t", start), text.size())};
        result.push_back(text.substr(start, end - start));
        start = end;
    }
    return result;
}

[[nodiscard]] bool parse_counters(const std::string_view line, InterfaceCounters& counters) {
    const std::size_t colon{line.find(':')};
    if (colon == std::string_view::npos) {
        return false;
    }
    const takt::Span<const char> name{takt::trim(span_of(line.substr(0U, colon)))};
    if (name.empty() || (name.size() > kMaxInterfaceName)) {
        return false;
    }
    const std::vector<std::string_view> fields{words(line.substr(colon + 1U), kNetDevFields)};
    if (fields.size() != kNetDevFields) {
        return false;
    }
    std::array<std::uint64_t, kNetDevFields> values{};
    for (std::size_t index{0U}; index < kNetDevFields; ++index) {
        const takt::Result<std::uint64_t> value{takt::parse_unsigned<std::uint64_t>(span_of(fields[index]))};
        if (!value.has_value()) {
            return false;
        }
        values[index] = value.value();
    }
    counters.name.assign(name.data(), name.size());
    // Receive: bytes packets errs drop fifo frame compressed multicast; transmit: bytes packets errs drop ...
    counters.received_bytes = values[0];
    counters.received_packets = values[1];
    counters.received_errors = values[2];
    counters.received_dropped = values[3];
    counters.sent_bytes = values[8];
    counters.sent_packets = values[9];
    counters.sent_errors = values[10];
    counters.sent_dropped = values[11];
    return true;
}

/// A fixed-size, possibly unterminated text field of a utmp record.
[[nodiscard]] std::string utmp_text(const std::uint8_t* const record, const std::size_t offset,
                                    const std::size_t size) {
    std::string text{};
    for (std::size_t index{0U}; (index < size) && (record[offset + index] != 0U); ++index) {
        text += static_cast<char>(record[offset + index]);
    }
    return text;
}

/// Reads a regular file of at most @p max_bytes without following a link at its last component or blocking on a FIFO.
[[nodiscard]] Expected<std::vector<std::uint8_t>> read_regular_file(const std::string& path,
                                                                    const std::size_t max_bytes) {
    using Bytes = std::vector<std::uint8_t>;
    const int descriptor{::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    if (descriptor < 0) {
        const int error{errno};
        return Expected<Bytes>::failure((error == ELOOP) ? takt::Status::kPermissionDenied : status_of_errno(error));
    }
    struct stat info{};
    if ((::fstat(descriptor, &info) != 0) || !S_ISREG(info.st_mode)) {
        static_cast<void>(::close(descriptor));  // nothing is lost when closing fails
        return Expected<Bytes>::failure(takt::Status::kPermissionDenied);
    }
    Bytes data(max_bytes);
    std::size_t total{0U};
    int error{0};
    for (std::size_t attempt{0U}; (attempt < kMaxReadAttempts) && (total < max_bytes); ++attempt) {
        const ssize_t count{::read(descriptor, data.data() + total, max_bytes - total)};
        if (count > 0) {
            total += static_cast<std::size_t>(count);
        } else if ((count < 0) && (errno == EINTR)) {
            continue;
        } else {
            error = (count < 0) ? errno : 0;
            break;
        }
    }
    static_cast<void>(::close(descriptor));  // nothing is lost when closing fails
    if (error != 0) {
        return Expected<Bytes>::failure(status_of_errno(error));
    }
    data.resize(total);
    return Expected<Bytes>::success(std::move(data));
}

}  // namespace

std::vector<InterfaceCounters> parse_net_dev(const std::string_view text) {
    std::vector<InterfaceCounters> interfaces{};
    std::size_t start{0U};
    for (std::size_t line_number{0U}; (start < text.size()) && (interfaces.size() < kMaxInterfaces); ++line_number) {
        const std::size_t end{std::min(text.find('\n', start), text.size())};
        const std::string_view line{text.substr(start, end - start)};
        start = end + 1U;
        InterfaceCounters counters{};
        if ((line_number >= kNetDevHeaderLines) && parse_counters(line, counters)) {
            interfaces.push_back(std::move(counters));
        }
    }
    return interfaces;
}

Expected<std::vector<InterfaceCounters>> read_net_dev(const SystemRoots& roots) {
    using Interfaces = std::vector<InterfaceCounters>;
    const Expected<std::string> text{read_kernel_text(roots.path("/proc/net/dev"), kMaxNetDevBytes)};
    if (!text.has_value()) {
        return Expected<Interfaces>::failure(text.status());
    }
    return Expected<Interfaces>::success(parse_net_dev(text.value()));
}

std::string read_operstate(const SystemRoots& roots, const std::string_view name) {
    if (name.empty() || (name.size() > kMaxInterfaceName) || (name == ".") || (name == "..") ||
        (name.find('/') != std::string_view::npos)) {
        return {};
    }
    const Expected<std::string> text{
        read_kernel_text(roots.path("/sys/class/net/" + std::string{name} + "/operstate"), kMaxOperstateBytes)};
    if (!text.has_value()) {
        return {};
    }
    const takt::Span<const char> state{takt::trim(span_of(text.value()))};
    return std::string{state.data(), state.size()};
}

std::vector<LoginRecord> parse_utmp(const takt::Span<const std::uint8_t> bytes) {
    std::vector<LoginRecord> records{};
    const std::size_t count{std::min(bytes.size() / kUtmpRecordBytes, kMaxUtmpRecords)};
    for (std::size_t index{0U}; index < count; ++index) {
        const std::uint8_t* const record{bytes.data() + (index * kUtmpRecordBytes)};
        std::int16_t type{0};
        std::memcpy(&type, record + kUtType, sizeof(type));
        if (type != kUserProcess) {
            continue;
        }
        LoginRecord login{};
        login.user = utmp_text(record, kUtUser, kUtUserBytes);
        if (login.user.empty()) {
            continue;
        }
        login.line = utmp_text(record, kUtLine, kUtLineBytes);
        login.host = utmp_text(record, kUtHost, kUtHostBytes);
        std::memcpy(&login.pid, record + kUtPid, sizeof(login.pid));
        std::int32_t seconds{0};
        std::memcpy(&seconds, record + kUtSeconds, sizeof(seconds));
        // glibc keeps 32-bit times here; read them as unsigned, which carries them past 2038.
        login.login_seconds = static_cast<std::int64_t>(static_cast<std::uint32_t>(seconds));
        records.push_back(std::move(login));
    }
    return records;
}

Expected<std::vector<LoginRecord>> read_logins(const SystemRoots& roots) {
    using Records = std::vector<LoginRecord>;
    Expected<std::vector<std::uint8_t>> bytes{read_regular_file(roots.path("/run/utmp"), kMaxUtmpBytes)};
    if (!bytes.has_value() && (bytes.status() == takt::Status::kNotFound)) {
        bytes = read_regular_file(roots.path("/var/run/utmp"), kMaxUtmpBytes);
    }
    if (!bytes.has_value()) {
        return Expected<Records>::failure(bytes.status());
    }
    std::vector<LoginRecord> all{
        parse_utmp(takt::Span<const std::uint8_t>{bytes.value().data(), bytes.value().size()})};
    Records alive{};
    for (LoginRecord& record : all) {
        // A record whose process is gone was left by a session that ended without writing its end.
        if ((record.pid > 0) && read_process_stat(roots, record.pid).has_value()) {
            alive.push_back(std::move(record));
        }
    }
    return Expected<Records>::success(std::move(alive));
}

}  // namespace house::platform
