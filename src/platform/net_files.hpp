/// @file net_files.hpp
/// @brief The network's files outside sock_diag: each interface's counters (/proc/net/dev) and state
///        (/sys/class/net/<name>/operstate), and who is logged in (the utmp file, /run/utmp).
///
/// Parsers are pure; readers take a SystemRoots so tests point them at a fixture tree. Only system calls of Linux
/// 3.10 are used.

#ifndef HOUSE_PLATFORM_NET_FILES_HPP
#define HOUSE_PLATFORM_NET_FILES_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/expected.hpp"
#include "platform/system_roots.hpp"
#include "takt/containers/span.hpp"

namespace house::platform {

/// One line of /proc/net/dev: what an interface moved since it came up.
struct InterfaceCounters final {
    std::string name;
    std::uint64_t received_bytes{0};
    std::uint64_t received_packets{0};
    std::uint64_t received_errors{0};
    std::uint64_t received_dropped{0};
    std::uint64_t sent_bytes{0};
    std::uint64_t sent_packets{0};
    std::uint64_t sent_errors{0};
    std::uint64_t sent_dropped{0};
};

/// The most interfaces read (a container host can have thousands of veths): the bound of the parser's loop.
inline constexpr std::size_t kMaxInterfaces{65536U};

/// Parses /proc/net/dev (two header lines, then "name: 16 numbers"). Lines that do not parse are skipped.
[[nodiscard]] std::vector<InterfaceCounters> parse_net_dev(std::string_view text);
/// @return the interfaces of this network namespace; kNotFound without /proc/net/dev.
[[nodiscard]] Expected<std::vector<InterfaceCounters>> read_net_dev(const SystemRoots& roots);
/// @return the interface's operstate ("up", "down", "unknown", "dormant"...); empty when it cannot be read or
///         @p name is not a plain interface name.
[[nodiscard]] std::string read_operstate(const SystemRoots& roots, std::string_view name);

/// One person logged in, from a USER_PROCESS record of utmp.
struct LoginRecord final {
    std::string user;
    std::string line;  ///< the terminal ("pts/0", "tty1"), or what the login manager wrote (":0", "seat0")
    std::string host;  ///< where from: a host name or address for ssh, the display for X; empty for a console
    std::int32_t pid{0};
    std::int64_t login_seconds{0};  ///< Unix time of the login
};

/// The size of one utmp record as glibc writes it on every architecture (32-bit times on 64-bit systems too).
inline constexpr std::size_t kUtmpRecordBytes{384U};
/// The most records read: the bound of the parser's loop.
inline constexpr std::size_t kMaxUtmpRecords{16384U};

/// Parses a utmp file (records of kUtmpRecordBytes in this machine's byte order). Only USER_PROCESS records with a
/// user are kept; a partial last record is ignored.
[[nodiscard]] std::vector<LoginRecord> parse_utmp(takt::Span<const std::uint8_t> bytes);
/// Reads /run/utmp (or /var/run/utmp), which must be a regular file (a link is not followed, a FIFO is refused).
/// Records whose process is gone (a session that ended without cleaning up) are left out.
/// @return kNotFound when this system keeps no utmp (musl systems, and some newer ones that use logind only).
[[nodiscard]] Expected<std::vector<LoginRecord>> read_logins(const SystemRoots& roots);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_NET_FILES_HPP
