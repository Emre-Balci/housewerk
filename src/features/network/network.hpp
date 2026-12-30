/// @file network.hpp
/// @brief The network at a glance (docs/FEATURES.md, 9, item 11): what each interface moves, which ports are open
///        and by which program, the connections and the processes behind them, who is connected from elsewhere and
///        who is logged in. Only reads.
///
/// Built from snapshots: the TCP and UDP tables (sock_diag), /proc/net/dev, and the socket inodes among each
/// process's descriptors. Two snapshots a moment apart give the rates. Another user's descriptors are readable only
/// as root: their sockets are then counted as hidden, never guessed. Snapshots are plain data, so the report is
/// tested on made-up ones. Only this network namespace is seen (a container has its own).

#ifndef HOUSE_FEATURES_NETWORK_NETWORK_HPP
#define HOUSE_FEATURES_NETWORK_NETWORK_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "platform/expected.hpp"
#include "platform/net_files.hpp"
#include "platform/sock_diag.hpp"
#include "platform/system_roots.hpp"
#include "platform/users.hpp"
#include "takt/core/status.hpp"

namespace house::network {

/// A process and the socket inodes among its descriptors, sorted.
struct ProcessSockets final {
    std::int32_t pid{0};
    std::string name;  ///< the kernel's name (comm)
    std::uint32_t uid{0};
    std::vector<std::uint64_t> inodes;
};

struct InterfaceSnapshot final {
    platform::InterfaceCounters counters;
    std::string state;  ///< operstate; empty when unknown
};

struct Snapshot final {
    std::int64_t taken_ns{0};  ///< MonotonicClock
    bool has_tcp{false};
    takt::Status tcp_status{takt::Status::kOk};
    bool has_udp{false};
    takt::Status udp_status{takt::Status::kOk};
    std::vector<platform::InetSocket> sockets;  ///< TCP and UDP, sorted by inode
    bool has_interfaces{false};
    std::vector<InterfaceSnapshot> interfaces;
    std::vector<ProcessSockets> processes;  ///< those with at least one socket, sorted by pid
    std::size_t unreadable_processes{0U};   ///< whose descriptors could not be listed (another user's, not as root)
};

using SocketReader = std::function<Expected<std::vector<platform::InetSocket>>(platform::SocketProtocol)>;

struct SnapshotOptions final {
    std::uint64_t max_fds{1048576U};  ///< descriptors looked at per process
    bool processes{true};             ///< map sockets to processes (walks /proc)
    SocketReader sockets;             ///< platform::read_inet_sockets when empty
};

[[nodiscard]] Snapshot take_snapshot(const platform::SystemRoots& roots, const SnapshotOptions& options);

/// An address and port as the person reads them: "192.0.2.7", "2001:db8::1", "*" for any address.
struct Endpoint final {
    std::string address;
    std::uint16_t port{0};
};

/// The process a socket belongs to.
struct Owner final {
    std::int32_t pid{0};
    std::string name;
};

struct InterfaceUsage final {
    std::string name;
    std::string state;                ///< "up", "down", "unknown"...; empty when not known
    std::uint64_t received_bytes{0};  ///< since it came up
    std::uint64_t sent_bytes{0};
    std::uint64_t errors{0};   ///< received and sent
    std::uint64_t dropped{0};  ///< received and sent
    bool has_rates{false};
    std::uint64_t received_per_second{0};
    std::uint64_t sent_per_second{0};
};

/// A port a program waits on: a TCP socket listening, or a UDP socket bound and unconnected.
struct ListeningPort final {
    platform::SocketProtocol protocol{platform::SocketProtocol::kTcp};
    Endpoint local;        ///< "*" when bound to every address (IPv4 and IPv6 rows of the same program are merged)
    bool loopback{false};  ///< only reachable from this machine
    std::uint32_t uid{0};
    std::string user;              ///< the account of uid; the number when it has no name
    std::vector<Owner> owners;     ///< empty when its process could not be seen (see Report::hidden_sockets)
    std::uint32_t connections{0};  ///< TCP: connections to it now
};

struct Connection final {
    platform::SocketProtocol protocol{platform::SocketProtocol::kTcp};
    Endpoint local;
    Endpoint remote;
    std::uint8_t state{0};  ///< a platform::SocketState value
    bool inbound{false};    ///< made to one of this machine's listening ports
    bool loopback{false};   ///< both ends on this machine
    std::uint32_t uid{0};
    std::string user;
    std::vector<Owner> owners;  ///< every process holding it (one, or a parent and its children); empty when unseen
    bool has_bytes{false};      ///< TCP with byte counters
    std::uint64_t bytes{0};     ///< sent and received since it opened
    bool has_rate{false};
    std::uint64_t bytes_per_second{0};
};

/// Another machine connected to this one: inbound connections grouped by the remote address.
struct Peer final {
    std::string address;
    std::uint32_t connections{0};
    std::vector<std::uint16_t> ports;   ///< this machine's ports it is connected to, ascending
    std::vector<std::string> programs;  ///< the programs serving it, sorted, each once
};

/// A process with sockets.
struct ProcessUsage final {
    std::int32_t pid{0};
    std::string name;
    std::uint32_t uid{0};
    std::string user;
    std::uint32_t connections{0};  ///< TCP and connected UDP sockets that are not listening
    std::uint32_t listening{0};
    bool has_rates{false};
    std::uint64_t sent_per_second{0};      ///< TCP only
    std::uint64_t received_per_second{0};  ///< TCP only
};

struct Login final {
    std::string user;
    std::string line;
    std::string host;  ///< empty for a local console
    std::int64_t login_seconds{0};
};

struct Report final {
    double seconds{0.0};  ///< between the two snapshots; 0 with one
    bool root{false};
    bool has_tcp{false};
    takt::Status tcp_status{takt::Status::kOk};
    bool has_udp{false};
    takt::Status udp_status{takt::Status::kOk};
    bool has_interfaces{false};
    std::vector<InterfaceUsage> interfaces;  ///< busiest first, then by name
    std::vector<ListeningPort> ports;        ///< by port, then protocol
    std::vector<Connection> connections;     ///< by program, then remote end
    std::vector<Peer> peers;                 ///< most connections first
    std::vector<ProcessUsage> processes;     ///< most traffic first, then most connections
    bool has_logins{false};
    takt::Status logins_status{takt::Status::kOk};
    std::vector<Login> logins;  ///< oldest login first
    /// Sockets of other users whose process could not be seen without root (their owner column is empty).
    std::size_t hidden_sockets{0U};
    std::size_t time_wait{0U};  ///< TCP connections closing (TIME_WAIT), left out unless ReportOptions::all
};

struct ReportOptions final {
    bool all{false};   ///< also TIME_WAIT connections
    bool root{false};  ///< this process is root: every process's descriptors were readable
    std::uint32_t uid{0};
    std::vector<platform::Account> accounts;  ///< for user names
};

/// The report of @p second, with the rates since @p first when it is not null (the same machine, taken earlier).
/// @p logins: who is logged in, or the reason it is not known.
[[nodiscard]] Report build_report(const Snapshot* first, const Snapshot& second,
                                  const Expected<std::vector<platform::LoginRecord>>& logins,
                                  const ReportOptions& options);

/// The name of a process as people know it: the file name of its first argument, cut at a space or a colon (the
/// title a daemon writes there: "sshd: alice [priv]"), which, unlike @p comm, a program renaming its main thread
/// ("MainThread") does not change; @p comm when there are no arguments (a kernel thread).
[[nodiscard]] std::string program_name(const std::vector<std::string>& command, const std::string& comm);
/// "192.0.2.7", "2001:db8::1", an IPv4-mapped IPv6 address as IPv4, and "*" for the any address.
[[nodiscard]] std::string address_text(const platform::SocketAddress& address, bool ipv6);
/// @return whether the address is on this machine only (127.0.0.0/8, ::1, ::ffff:127.0.0.0/104).
[[nodiscard]] bool is_loopback(const platform::SocketAddress& address, bool ipv6) noexcept;

}  // namespace house::network

#endif  // HOUSE_FEATURES_NETWORK_NETWORK_HPP
