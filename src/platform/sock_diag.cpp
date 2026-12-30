#include "platform/sock_diag.hpp"

#include <arpa/inet.h>
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sock_diag.h>
#include <linux/tcp.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstring>

#include "platform/proc.hpp"

namespace house::platform {

namespace {

constexpr std::size_t kAlign{4U};
constexpr std::size_t kIpv4Bytes{4U};
constexpr std::size_t kBufferBytes{65536U};
/// Datagrams of one dump: each holds at least one socket, so the socket bound bounds them too.
constexpr std::size_t kMaxDatagrams{kMaxTcpSockets};
constexpr long kReceiveSeconds{5};
/// Receives interrupted by a signal are tried again this often.
constexpr std::size_t kMaxInterruptedReceives{100U};

[[nodiscard]] constexpr std::size_t aligned(const std::size_t size) noexcept {
    return (size + kAlign - 1U) & ~(kAlign - 1U);
}

/// A file descriptor closed when it goes out of scope.
class Descriptor final {
public:
    explicit Descriptor(const int descriptor) noexcept : descriptor_{descriptor} {}
    ~Descriptor() {
        if (descriptor_ >= 0) {
            static_cast<void>(::close(descriptor_));  // whoever wrote has checked the writes
        }
    }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    Descriptor(Descriptor&&) = delete;
    Descriptor& operator=(Descriptor&&) = delete;
    [[nodiscard]] int get() const noexcept {
        return descriptor_;
    }

private:
    int descriptor_{-1};
};

/// Reads the attributes after an inet_diag_msg: only INET_DIAG_INFO (tcp_info) is used.
void read_attributes(const takt::Span<const std::uint8_t> data, std::size_t offset, const std::size_t end,
                     InetSocket& socket) {
    // Each attribute is at least its header long, so the loop ends within (end - offset) / 4 rounds.
    for (std::size_t round{0U}; (round <= (end / kAlign)) && ((offset + sizeof(rtattr)) <= end); ++round) {
        rtattr attribute{};
        std::memcpy(&attribute, data.data() + offset, sizeof(attribute));
        const std::size_t length{attribute.rta_len};
        if ((length < sizeof(rtattr)) || ((offset + length) > end)) {
            return;
        }
        if (attribute.rta_type == INET_DIAG_INFO) {
            const std::size_t payload{length - aligned(sizeof(rtattr))};
            tcp_info info{};
            std::memcpy(&info, data.data() + offset + aligned(sizeof(rtattr)), std::min(payload, sizeof(info)));
            socket.has_bytes = payload >= (offsetof(tcp_info, tcpi_bytes_received) + sizeof(info.tcpi_bytes_received));
            if (socket.has_bytes) {
                socket.bytes_acked = info.tcpi_bytes_acked;
                socket.bytes_received = info.tcpi_bytes_received;
            }
        }
        offset += aligned(length);
    }
}

[[nodiscard]] takt::Status dump_family(const int descriptor, const std::uint8_t family, const SocketProtocol protocol,
                                       std::vector<InetSocket>& sockets) {
    struct Request final {
        nlmsghdr header;
        inet_diag_req_v2 body;
    };
    Request request{};
    request.header.nlmsg_len = sizeof(request);
    request.header.nlmsg_type = SOCK_DIAG_BY_FAMILY;
    request.header.nlmsg_flags = static_cast<std::uint16_t>(NLM_F_REQUEST | NLM_F_DUMP);
    request.body.sdiag_family = family;
    const bool tcp{protocol == SocketProtocol::kTcp};
    request.body.sdiag_protocol = static_cast<std::uint8_t>(tcp ? IPPROTO_TCP : IPPROTO_UDP);
    request.body.idiag_states = ~0U;
    // tcp_info exists only for TCP; no extension of a UDP socket is used.
    request.body.idiag_ext = tcp ? static_cast<std::uint8_t>(1U << (INET_DIAG_INFO - 1U)) : std::uint8_t{0U};
    // An unconnected netlink socket sends to the kernel (port 0) when no address is given.
    const ssize_t sent{::send(descriptor, &request, sizeof(request), 0)};
    if (sent != static_cast<ssize_t>(sizeof(request))) {
        return status_of_errno(errno);
    }
    std::vector<std::uint8_t> buffer(kBufferBytes);
    bool done{false};
    takt::Status status{takt::Status::kOk};
    for (std::size_t datagram{0U}; !done && takt::is_ok(status) && (datagram < kMaxDatagrams); ++datagram) {
        const ssize_t received{::recv(descriptor, buffer.data(), buffer.size(), 0)};
        if ((received < 0) && (errno == EINTR)) {
            status = takt::Status::kOk;
        } else if ((received < 0) && (errno == EAGAIN)) {
            status = takt::Status::kTimeout;
        } else if (received < 0) {
            status = status_of_errno(errno);
        } else if (received == 0) {
            status = takt::Status::kDisconnected;
        } else {
            status = parse_sock_diag(takt::Span<const std::uint8_t>{buffer.data(), static_cast<std::size_t>(received)},
                                     sockets, done, protocol);
        }
        if (sockets.size() >= kMaxTcpSockets) {
            done = true;
        }
    }
    return status;
}

/// The socket an inet_diag_msg describes, without its attributes.
[[nodiscard]] InetSocket socket_of(const inet_diag_msg& message, const SocketProtocol protocol) {
    InetSocket socket{};
    socket.inode = message.idiag_inode;
    socket.uid = message.idiag_uid;
    socket.protocol = protocol;
    socket.ipv6 = message.idiag_family == AF_INET6;
    const std::size_t address_bytes{socket.ipv6 ? socket.local_address.size() : kIpv4Bytes};
    std::memcpy(socket.local_address.data(), &message.id.idiag_src[0], address_bytes);
    std::memcpy(socket.remote_address.data(), &message.id.idiag_dst[0], address_bytes);
    socket.local_port = ntohs(message.id.idiag_sport);
    socket.remote_port = ntohs(message.id.idiag_dport);
    socket.state = message.idiag_state;
    socket.interface_index = message.id.idiag_if;
    socket.cookie[0] = message.id.idiag_cookie[0];
    socket.cookie[1] = message.id.idiag_cookie[1];
    socket.receive_queue = message.idiag_rqueue;
    socket.send_queue = message.idiag_wqueue;
    if (protocol == SocketProtocol::kTcp) {
        socket.listening = message.idiag_state == static_cast<std::uint8_t>(SocketState::kListen);
    } else {
        socket.listening =
            (message.idiag_state == static_cast<std::uint8_t>(SocketState::kClose)) && (socket.remote_port == 0U);
    }
    return socket;
}

}  // namespace

takt::Status parse_sock_diag(const takt::Span<const std::uint8_t> datagram, std::vector<InetSocket>& sockets,
                             bool& done, const SocketProtocol protocol) {
    std::size_t offset{0U};
    // Each message is at least its header long: the loop ends within size / 16 rounds.
    for (std::size_t round{0U}; (round <= datagram.size()) && ((offset + sizeof(nlmsghdr)) <= datagram.size());
         ++round) {
        nlmsghdr header{};
        std::memcpy(&header, datagram.data() + offset, sizeof(header));
        const std::size_t length{header.nlmsg_len};
        if ((length < sizeof(nlmsghdr)) || ((offset + length) > datagram.size())) {
            return takt::Status::kInvalidArgument;
        }
        const std::size_t body{offset + aligned(sizeof(nlmsghdr))};
        if (header.nlmsg_type == NLMSG_DONE) {
            done = true;
            return takt::Status::kOk;
        }
        if (header.nlmsg_type == NLMSG_ERROR) {
            int error{0};
            if ((body + sizeof(error)) <= (offset + length)) {
                std::memcpy(&error, datagram.data() + body, sizeof(error));
            }
            done = true;
            return (error == 0) ? takt::Status::kOk : status_of_errno(-error);
        }
        if ((header.nlmsg_type == SOCK_DIAG_BY_FAMILY) && ((body + sizeof(inet_diag_msg)) <= (offset + length))) {
            inet_diag_msg message{};
            std::memcpy(&message, datagram.data() + body, sizeof(message));
            InetSocket socket{socket_of(message, protocol)};
            read_attributes(datagram, body + aligned(sizeof(inet_diag_msg)), offset + length, socket);
            sockets.push_back(socket);
        }
        offset += aligned(length);
    }
    return takt::Status::kOk;
}

Expected<std::vector<InetSocket>> read_inet_sockets(const SocketProtocol protocol) {
    using Sockets = std::vector<InetSocket>;
    const Descriptor descriptor{::socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_SOCK_DIAG)};
    if (descriptor.get() < 0) {
        const int error{errno};
        return Expected<Sockets>::failure(((error == EPROTONOSUPPORT) || (error == EAFNOSUPPORT))
                                              ? takt::Status::kNotSupported
                                              : status_of_errno(error));
    }
    timeval timeout{};
    timeout.tv_sec = kReceiveSeconds;
    // Cannot fail: the option and its size are valid.
    static_cast<void>(::setsockopt(descriptor.get(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)));
    Sockets sockets{};
    takt::Status status{dump_family(descriptor.get(), AF_INET, protocol, sockets)};
    if (takt::is_ok(status)) {
        status = dump_family(descriptor.get(), AF_INET6, protocol, sockets);
    }
    // A kernel without the inet_diag module (or, for UDP, udp_diag) answers ENOENT.
    if (status == takt::Status::kNotFound) {
        status = takt::Status::kNotSupported;
    }
    return takt::is_ok(status) ? Expected<Sockets>::success(std::move(sockets)) : Expected<Sockets>::failure(status);
}

Expected<std::vector<TcpSocket>> read_tcp_sockets() {
    return read_inet_sockets(SocketProtocol::kTcp);
}

std::vector<std::uint8_t> destroy_request(const InetSocket& socket) {
    struct Request final {
        nlmsghdr header;
        inet_diag_req_v2 body;
    };
    Request request{};
    request.header.nlmsg_len = sizeof(request);
    request.header.nlmsg_type = SOCK_DESTROY;
    request.header.nlmsg_flags = static_cast<std::uint16_t>(NLM_F_REQUEST | NLM_F_ACK);
    request.body.sdiag_family = static_cast<std::uint8_t>(socket.ipv6 ? AF_INET6 : AF_INET);
    request.body.sdiag_protocol =
        static_cast<std::uint8_t>((socket.protocol == SocketProtocol::kTcp) ? IPPROTO_TCP : IPPROTO_UDP);
    request.body.idiag_states = ~0U;
    request.body.id.idiag_sport = htons(socket.local_port);
    request.body.id.idiag_dport = htons(socket.remote_port);
    const std::size_t address_bytes{socket.ipv6 ? socket.local_address.size() : kIpv4Bytes};
    std::memcpy(&request.body.id.idiag_src[0], socket.local_address.data(), address_bytes);
    std::memcpy(&request.body.id.idiag_dst[0], socket.remote_address.data(), address_bytes);
    request.body.id.idiag_if = socket.interface_index;
    request.body.id.idiag_cookie[0] = socket.cookie[0];
    request.body.id.idiag_cookie[1] = socket.cookie[1];
    std::vector<std::uint8_t> bytes(sizeof(request));
    std::memcpy(bytes.data(), &request, sizeof(request));
    return bytes;
}

takt::Status destroy_socket(const InetSocket& socket) {
    const Descriptor descriptor{::socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_SOCK_DIAG)};
    if (descriptor.get() < 0) {
        const int error{errno};
        return ((error == EPROTONOSUPPORT) || (error == EAFNOSUPPORT)) ? takt::Status::kNotSupported
                                                                       : status_of_errno(error);
    }
    timeval timeout{};
    timeout.tv_sec = kReceiveSeconds;
    // Cannot fail: the option and its size are valid.
    static_cast<void>(::setsockopt(descriptor.get(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)));
    const std::vector<std::uint8_t> request{destroy_request(socket)};
    const ssize_t sent{::send(descriptor.get(), request.data(), request.size(), 0)};
    if (sent != static_cast<ssize_t>(request.size())) {
        return status_of_errno(errno);
    }
    // The answer is one acknowledgement: an NLMSG_ERROR whose error is 0 when the socket was destroyed.
    std::array<std::uint8_t, sizeof(nlmsghdr) + sizeof(nlmsgerr)> answer{};
    ssize_t received{-1};
    for (std::size_t attempt{0U}; attempt < kMaxInterruptedReceives; ++attempt) {
        received = ::recv(descriptor.get(), answer.data(), answer.size(), 0);
        if ((received >= 0) || (errno != EINTR)) {
            break;
        }
    }
    if (received < 0) {
        return (errno == EAGAIN) ? takt::Status::kTimeout : status_of_errno(errno);
    }
    nlmsghdr header{};
    int error{0};
    if ((static_cast<std::size_t>(received) < (sizeof(header) + sizeof(error)))) {
        return takt::Status::kInvalidArgument;
    }
    std::memcpy(&header, answer.data(), sizeof(header));
    std::memcpy(&error, answer.data() + aligned(sizeof(nlmsghdr)), sizeof(error));
    if (header.nlmsg_type != NLMSG_ERROR) {
        return takt::Status::kInvalidArgument;
    }
    if (error == 0) {
        return takt::Status::kOk;
    }
    // ESTALE: the cookie names another socket than the one with these addresses now. EINVAL and EOPNOTSUPP: a kernel
    // that cannot destroy sockets of this protocol.
    const int code{-error};
    if ((code == ESTALE) || (code == ENOENT)) {
        return takt::Status::kNotFound;
    }
    if ((code == EOPNOTSUPP) || (code == EINVAL)) {
        return takt::Status::kNotSupported;
    }
    return status_of_errno(code);
}

}  // namespace house::platform
