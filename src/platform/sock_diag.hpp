/// @file sock_diag.hpp
/// @brief The machine's TCP and UDP sockets from the kernel's sock_diag netlink interface (Linux 3.3): protocol,
///        state, owner, local and remote address and port, inode (which /proc/<pid>/fd links to) and, from tcp_info,
///        the bytes each TCP socket moved.
///
/// Every process may ask; the kernel answers with every socket of the network namespace. Mapping a socket to its
/// process needs that process's descriptors, so other users' only as root.

#ifndef HOUSE_PLATFORM_SOCK_DIAG_HPP
#define HOUSE_PLATFORM_SOCK_DIAG_HPP

#include <array>
#include <cstdint>
#include <vector>

#include "platform/expected.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"

namespace house::platform {

enum class SocketProtocol : std::uint8_t { kTcp, kUdp };

/// The kernel's TCP states (include/net/tcp_states.h), which sock_diag also reports for UDP: an unconnected UDP
/// socket is kClose, a connected one kEstablished.
enum class SocketState : std::uint8_t {
    kUnknown = 0U,
    kEstablished = 1U,
    kSynSent = 2U,
    kSynReceived = 3U,
    kFinWait1 = 4U,
    kFinWait2 = 5U,
    kTimeWait = 6U,
    kClose = 7U,
    kCloseWait = 8U,
    kLastAck = 9U,
    kListen = 10U,
    kClosing = 11U,
    kNewSynReceived = 12U,
};

/// An address as the kernel gives it: 4 bytes for IPv4 (the rest zero), 16 for IPv6, network byte order.
using SocketAddress = std::array<std::uint8_t, 16U>;

struct InetSocket final {
    std::uint64_t inode{0};
    std::uint32_t uid{0};
    SocketProtocol protocol{SocketProtocol::kTcp};
    bool ipv6{false};  ///< the address family: false AF_INET, true AF_INET6
    SocketAddress local_address{};
    std::uint16_t local_port{0};
    SocketAddress remote_address{};
    std::uint16_t remote_port{0};
    std::uint8_t state{0};  ///< a SocketState value
    /// TCP: in the listen state. UDP: bound and unconnected (state close with no remote port), which is how a UDP
    /// server waits.
    bool listening{false};
    std::uint32_t interface_index{0};  ///< the interface it is bound to (link-local addresses); 0 for none
    /// The kernel's identity of the socket: destroy_socket() gives it back, so a socket that took this one's
    /// addresses meanwhile is never the one closed.
    std::array<std::uint32_t, 2U> cookie{};
    std::uint32_t receive_queue{0};   ///< bytes waiting to be read (TCP listening: connections waiting for accept)
    std::uint32_t send_queue{0};      ///< bytes not yet sent or acknowledged (TCP listening: the backlog)
    bool has_bytes{false};            ///< tcp_info carried the byte counters (Linux 4.1 and 4.2 and newer)
    std::uint64_t bytes_acked{0};     ///< sent and acknowledged
    std::uint64_t bytes_received{0};  ///< received
};

/// The name the process check (TCP only) knew it by.
using TcpSocket = InetSocket;

/// The most sockets read: a busy server's worth, bounding the receive loop.
inline constexpr std::size_t kMaxTcpSockets{1048576U};

/// Parses one netlink datagram of a sock_diag dump of @p protocol into @p sockets (appended).
/// @return kOk with @p done set at NLMSG_DONE; kInvalidArgument for a malformed message; the kernel's error for an
///         NLMSG_ERROR answer (kPermissionDenied, kNotSupported...).
[[nodiscard]] takt::Status parse_sock_diag(takt::Span<const std::uint8_t> datagram, std::vector<InetSocket>& sockets,
                                           bool& done, SocketProtocol protocol = SocketProtocol::kTcp);

/// @return every socket of @p protocol, IPv4 and IPv6. kNotSupported when the kernel has no sock_diag for it (no
///         inet_diag, or for UDP no udp_diag module).
[[nodiscard]] Expected<std::vector<InetSocket>> read_inet_sockets(SocketProtocol protocol);

/// @return every TCP socket, IPv4 and IPv6 (read_inet_sockets(SocketProtocol::kTcp)).
[[nodiscard]] Expected<std::vector<TcpSocket>> read_tcp_sockets();

/// The SOCK_DESTROY request for @p socket (its family, protocol, addresses, ports, interface and cookie), as sent.
[[nodiscard]] std::vector<std::uint8_t> destroy_request(const InetSocket& socket);

/// Closes @p socket, as read by read_inet_sockets(), through sock_diag's SOCK_DESTROY (Linux 4.5, what `ss -K`
/// uses): the kernel ends it at once (a TCP connection is reset, so the other end learns it is gone) and the program
/// holding it gets an error on its next use. Needs CAP_NET_ADMIN (root). Only system calls of Linux 3.10 are made;
/// an older kernel answers kNotSupported.
/// @return kOk; kPermissionDenied without CAP_NET_ADMIN; kNotSupported when the kernel cannot destroy sockets
///         (CONFIG_INET_DIAG_DESTROY off, or before 4.5); kNotFound when the socket is gone, or its cookie no longer
///         matches (another socket has its addresses now).
[[nodiscard]] takt::Status destroy_socket(const InetSocket& socket);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_SOCK_DIAG_HPP
