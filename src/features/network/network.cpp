#include "features/network/network.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <utility>

#include "platform/proc.hpp"
#include "platform/process_files.hpp"
#include "takt/time/clock.hpp"

namespace house::network {

namespace {

using platform::InetSocket;
using platform::SocketProtocol;
using platform::SocketState;

constexpr double kNanosPerSecond{1e9};
constexpr std::size_t kIpv4Bytes{4U};
constexpr std::size_t kMappedPrefixBytes{10U};  ///< ::ffff:a.b.c.d: ten zero bytes, then 0xff 0xff
constexpr std::size_t kMappedIpv4Offset{12U};
constexpr std::uint8_t kLoopbackNet{127U};

[[nodiscard]] bool all_zero(const platform::SocketAddress& address, const std::size_t from,
                            const std::size_t count) noexcept {
    return std::all_of(address.begin() + static_cast<std::ptrdiff_t>(from),
                       address.begin() + static_cast<std::ptrdiff_t>(from + count),
                       [](const std::uint8_t byte) { return byte == 0U; });
}

[[nodiscard]] bool is_mapped_ipv4(const platform::SocketAddress& address) noexcept {
    return all_zero(address, 0U, kMappedPrefixBytes) && (address[kMappedPrefixBytes] == 0xFFU) &&
           (address[kMappedPrefixBytes + 1U] == 0xFFU);
}

[[nodiscard]] std::string ntop(const int family, const std::uint8_t* const bytes) {
    std::array<char, INET6_ADDRSTRLEN> text{};
    const char* const written{::inet_ntop(family, bytes, text.data(), static_cast<socklen_t>(text.size()))};
    return (written == nullptr) ? std::string{"?"} : std::string{text.data()};
}

[[nodiscard]] const InetSocket* find_socket(const std::vector<InetSocket>& sockets, const std::uint64_t inode) {
    const auto found{std::lower_bound(
        sockets.begin(), sockets.end(), inode,
        [](const InetSocket& socket, const std::uint64_t key) noexcept { return socket.inode < key; })};
    return ((found != sockets.end()) && (found->inode == inode)) ? &*found : nullptr;
}

/// The growth of a counter between two snapshots; 0 when it went down (a reused inode).
[[nodiscard]] std::uint64_t growth(const std::uint64_t then, const std::uint64_t now) noexcept {
    return (now >= then) ? (now - then) : 0U;
}

[[nodiscard]] std::uint64_t per_second(const std::uint64_t bytes, const double seconds) noexcept {
    return (seconds > 0.0) ? static_cast<std::uint64_t>(static_cast<double>(bytes) / seconds) : 0U;
}

/// Names of accounts by uid; the number for one without a name.
class UserNames final {
public:
    explicit UserNames(const std::vector<platform::Account>& accounts) {
        for (const platform::Account& account : accounts) {
            static_cast<void>(names_.emplace(account.uid, account.name));
        }
    }
    [[nodiscard]] std::string of(const std::uint32_t uid) const {
        const auto found{names_.find(uid)};
        return (found != names_.end()) ? found->second : std::to_string(uid);
    }

private:
    std::map<std::uint32_t, std::string> names_;
};

/// Every process holding each socket inode.
using Owners = std::map<std::uint64_t, std::vector<Owner>>;

[[nodiscard]] Owners owners_of(const Snapshot& snapshot) {
    Owners owners{};
    for (const ProcessSockets& process : snapshot.processes) {
        for (const std::uint64_t inode : process.inodes) {
            owners[inode].push_back(Owner{process.pid, process.name});
        }
    }
    return owners;
}

[[nodiscard]] std::vector<Owner> owners_for(const Owners& owners, const std::uint64_t inode) {
    const auto found{owners.find(inode)};
    return ((inode != 0U) && (found != owners.end())) ? found->second : std::vector<Owner>{};
}

[[nodiscard]] Endpoint local_endpoint(const InetSocket& socket) {
    return Endpoint{address_text(socket.local_address, socket.ipv6), socket.local_port};
}

/// Whether a TCP connection was made to one of this machine's listening sockets.
[[nodiscard]] bool is_inbound(const InetSocket& socket, const std::vector<const InetSocket*>& listeners) {
    return std::any_of(listeners.begin(), listeners.end(), [&socket](const InetSocket* const listener) {
        const bool any{address_text(listener->local_address, listener->ipv6) == "*"};
        return (listener->local_port == socket.local_port) &&
               (any || ((listener->ipv6 == socket.ipv6) && (listener->local_address == socket.local_address)));
    });
}

[[nodiscard]] bool same_pids(const std::vector<Owner>& left, const std::vector<Owner>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index{0U}; index < left.size(); ++index) {
        if (left[index].pid != right[index].pid) {
            return false;
        }
    }
    return true;
}

void add_port(std::vector<ListeningPort>& ports, ListeningPort port) {
    // The IPv4 and IPv6 sockets of a program listening on every address become one row.
    for (ListeningPort& known : ports) {
        if ((known.protocol == port.protocol) && (known.local.port == port.local.port) &&
            (known.local.address == port.local.address) && (known.uid == port.uid) &&
            same_pids(known.owners, port.owners)) {
            return;
        }
    }
    ports.push_back(std::move(port));
}

[[nodiscard]] std::vector<InterfaceUsage> interface_usage(const Snapshot* const first, const Snapshot& second,
                                                          const double seconds) {
    std::vector<InterfaceUsage> rows{};
    for (const InterfaceSnapshot& now : second.interfaces) {
        InterfaceUsage row{};
        row.name = now.counters.name;
        row.state = now.state;
        row.received_bytes = now.counters.received_bytes;
        row.sent_bytes = now.counters.sent_bytes;
        row.errors = now.counters.received_errors + now.counters.sent_errors;
        row.dropped = now.counters.received_dropped + now.counters.sent_dropped;
        if ((first != nullptr) && (seconds > 0.0)) {
            for (const InterfaceSnapshot& then : first->interfaces) {
                if (then.counters.name == row.name) {
                    row.has_rates = true;
                    row.received_per_second =
                        per_second(growth(then.counters.received_bytes, row.received_bytes), seconds);
                    row.sent_per_second = per_second(growth(then.counters.sent_bytes, row.sent_bytes), seconds);
                    break;
                }
            }
        }
        rows.push_back(std::move(row));
    }
    std::sort(rows.begin(), rows.end(), [](const InterfaceUsage& left, const InterfaceUsage& right) {
        const std::uint64_t left_key{left.has_rates ? (left.received_per_second + left.sent_per_second)
                                                    : (left.received_bytes + left.sent_bytes)};
        const std::uint64_t right_key{right.has_rates ? (right.received_per_second + right.sent_per_second)
                                                      : (right.received_bytes + right.sent_bytes)};
        return (left_key != right_key) ? (left_key > right_key) : (left.name < right.name);
    });
    return rows;
}

[[nodiscard]] std::vector<ProcessUsage> process_usage(const Snapshot* const first, const Snapshot& second,
                                                      const double seconds, const UserNames& users) {
    std::vector<ProcessUsage> rows{};
    const bool rates{(first != nullptr) && (seconds > 0.0)};
    for (const ProcessSockets& process : second.processes) {
        ProcessUsage row{};
        row.pid = process.pid;
        row.name = process.name;
        row.uid = process.uid;
        row.user = users.of(process.uid);
        row.has_rates = rates;
        std::uint64_t sent{0U};
        std::uint64_t received{0U};
        for (const std::uint64_t inode : process.inodes) {
            const InetSocket* const now{find_socket(second.sockets, inode)};
            if (now == nullptr) {
                continue;  // a Unix socket, or one of another namespace
            }
            if (now->listening) {
                ++row.listening;
            } else {
                ++row.connections;
            }
            const InetSocket* const then{rates ? find_socket(first->sockets, inode) : nullptr};
            if ((then != nullptr) && now->has_bytes && then->has_bytes) {
                sent += growth(then->bytes_acked, now->bytes_acked);
                received += growth(then->bytes_received, now->bytes_received);
            }
        }
        if ((row.connections + row.listening) == 0U) {
            continue;
        }
        row.sent_per_second = per_second(sent, seconds);
        row.received_per_second = per_second(received, seconds);
        rows.push_back(std::move(row));
    }
    std::sort(rows.begin(), rows.end(), [](const ProcessUsage& left, const ProcessUsage& right) {
        const std::uint64_t left_rate{left.sent_per_second + left.received_per_second};
        const std::uint64_t right_rate{right.sent_per_second + right.received_per_second};
        if (left_rate != right_rate) {
            return left_rate > right_rate;
        }
        if (left.connections != right.connections) {
            return left.connections > right.connections;
        }
        return left.pid < right.pid;
    });
    return rows;
}

[[nodiscard]] std::vector<Peer> peers_of(const std::vector<Connection>& connections) {
    std::map<std::string, Peer> by_address{};
    std::map<std::string, std::set<std::uint16_t>> ports{};
    std::map<std::string, std::set<std::string>> programs{};
    for (const Connection& connection : connections) {
        if (!connection.inbound || connection.loopback) {
            continue;
        }
        Peer& peer{by_address[connection.remote.address]};
        peer.address = connection.remote.address;
        ++peer.connections;
        static_cast<void>(ports[peer.address].insert(connection.local.port));
        for (const Owner& owner : connection.owners) {
            static_cast<void>(programs[peer.address].insert(owner.name));
        }
    }
    std::vector<Peer> peers{};
    for (auto& entry : by_address) {
        Peer peer{std::move(entry.second)};
        const std::set<std::uint16_t>& its_ports{ports[peer.address]};
        peer.ports.assign(its_ports.begin(), its_ports.end());
        const std::set<std::string>& its_programs{programs[peer.address]};
        peer.programs.assign(its_programs.begin(), its_programs.end());
        peers.push_back(std::move(peer));
    }
    std::stable_sort(peers.begin(), peers.end(),
                     [](const Peer& left, const Peer& right) { return left.connections > right.connections; });
    return peers;
}

[[nodiscard]] std::string first_owner_name(const std::vector<Owner>& owners) {
    return owners.empty() ? std::string{} : owners.front().name;
}

[[nodiscard]] ListeningPort port_of(const InetSocket& socket, std::vector<Owner> owners, const UserNames& users) {
    ListeningPort port{};
    port.protocol = socket.protocol;
    port.local = local_endpoint(socket);
    port.loopback = is_loopback(socket.local_address, socket.ipv6);
    port.uid = socket.uid;
    port.user = users.of(socket.uid);
    port.owners = std::move(owners);
    return port;
}

/// What the report needs to turn a socket into a connection.
struct ConnectionContext final {
    const std::vector<const InetSocket*>* listeners{nullptr};
    const Snapshot* earlier{nullptr};  ///< null without rates
    double seconds{0.0};
    const UserNames* users{nullptr};
};

[[nodiscard]] Connection connection_of(const InetSocket& socket, std::vector<Owner> owners,
                                       const ConnectionContext& context) {
    Connection connection{};
    connection.protocol = socket.protocol;
    connection.local = local_endpoint(socket);
    connection.remote = Endpoint{address_text(socket.remote_address, socket.ipv6), socket.remote_port};
    connection.state = socket.state;
    connection.inbound = (socket.protocol == SocketProtocol::kTcp) && is_inbound(socket, *context.listeners);
    connection.loopback = is_loopback(socket.remote_address, socket.ipv6);
    connection.uid = socket.uid;
    connection.user = context.users->of(socket.uid);
    connection.owners = std::move(owners);
    connection.has_bytes = socket.has_bytes;
    connection.bytes = socket.bytes_acked + socket.bytes_received;
    const InetSocket* const then{(context.earlier != nullptr) ? find_socket(context.earlier->sockets, socket.inode)
                                                              : nullptr};
    if ((then != nullptr) && (socket.inode != 0U) && socket.has_bytes && then->has_bytes) {
        connection.has_rate = true;
        connection.bytes_per_second =
            per_second(growth(then->bytes_acked + then->bytes_received, connection.bytes), context.seconds);
    }
    return connection;
}

/// Puts each socket of @p second into the report's ports or connections, and counts the hidden and closing ones.
void classify_sockets(const Snapshot* const earlier, const Snapshot& second, const ReportOptions& options,
                      const UserNames& users, Report& report) {
    const Owners owners{owners_of(second)};
    std::vector<const InetSocket*> listeners{};
    for (const InetSocket& socket : second.sockets) {
        if (socket.listening && (socket.protocol == SocketProtocol::kTcp)) {
            listeners.push_back(&socket);
        }
    }
    const ConnectionContext context{&listeners, earlier, report.seconds, &users};
    for (const InetSocket& socket : second.sockets) {
        std::vector<Owner> holders{owners_for(owners, socket.inode)};
        if (holders.empty() && (socket.inode != 0U) && !options.root && (socket.uid != options.uid)) {
            ++report.hidden_sockets;
        }
        const bool closing{socket.state == static_cast<std::uint8_t>(SocketState::kTimeWait)};
        report.time_wait += closing ? 1U : 0U;
        if (socket.listening) {
            add_port(report.ports, port_of(socket, std::move(holders), users));
        } else if ((socket.protocol == SocketProtocol::kUdp) && (socket.remote_port == 0U)) {
            // Bound to a remote address but not to a port: nothing to show.
        } else if (!closing || options.all) {
            report.connections.push_back(connection_of(socket, std::move(holders), context));
        } else {
            // A closing connection, left out unless asked for.
        }
    }
}

void count_port_connections(std::vector<ListeningPort>& ports, const std::vector<Connection>& connections) {
    for (ListeningPort& port : ports) {
        if (port.protocol != SocketProtocol::kTcp) {
            continue;
        }
        for (const Connection& connection : connections) {
            if (connection.inbound && (connection.local.port == port.local.port) &&
                ((port.local.address == "*") || (port.local.address == connection.local.address))) {
                ++port.connections;
            }
        }
    }
}

void sort_ports(std::vector<ListeningPort>& ports) {
    std::sort(ports.begin(), ports.end(), [](const ListeningPort& left, const ListeningPort& right) {
        if (left.local.port != right.local.port) {
            return left.local.port < right.local.port;
        }
        if (left.protocol != right.protocol) {
            return left.protocol < right.protocol;
        }
        return left.local.address < right.local.address;
    });
}

void sort_connections(std::vector<Connection>& connections) {
    std::sort(connections.begin(), connections.end(), [](const Connection& left, const Connection& right) {
        if (left.loopback != right.loopback) {
            return !left.loopback;  // other machines first: what this machine talks to
        }
        const std::string left_name{first_owner_name(left.owners)};
        const std::string right_name{first_owner_name(right.owners)};
        if (left_name.empty() != right_name.empty()) {
            return !left_name.empty();  // unseen owners last
        }
        if (left_name != right_name) {
            return left_name < right_name;
        }
        if (left.remote.address != right.remote.address) {
            return left.remote.address < right.remote.address;
        }
        return left.remote.port < right.remote.port;
    });
}

/// The logins, oldest first.
[[nodiscard]] std::vector<Login> logins_of(const std::vector<platform::LoginRecord>& records) {
    std::vector<Login> logins{};
    logins.reserve(records.size());
    for (const platform::LoginRecord& record : records) {
        logins.push_back(Login{record.user, record.line, record.host, record.login_seconds});
    }
    std::stable_sort(logins.begin(), logins.end(),
                     [](const Login& left, const Login& right) { return left.login_seconds < right.login_seconds; });
    return logins;
}

}  // namespace

std::string program_name(const std::vector<std::string>& command, const std::string& comm) {
    if (command.empty() || command.front().empty()) {
        return comm;
    }
    // "sshd: alice [priv]" and "nginx: worker process" are titles a daemon wrote over its arguments.
    std::string first{command.front().substr(0U, command.front().find_first_of(" :"))};
    const std::size_t slash{first.rfind('/')};
    if (slash != std::string::npos) {
        first.erase(0U, slash + 1U);
    }
    return first.empty() ? comm : first;
}

std::string address_text(const platform::SocketAddress& address, const bool ipv6) {
    if (!ipv6) {
        return all_zero(address, 0U, kIpv4Bytes) ? std::string{"*"} : ntop(AF_INET, address.data());
    }
    if (all_zero(address, 0U, address.size())) {
        return std::string{"*"};
    }
    if (is_mapped_ipv4(address)) {
        return ntop(AF_INET, address.data() + kMappedIpv4Offset);
    }
    return ntop(AF_INET6, address.data());
}

bool is_loopback(const platform::SocketAddress& address, const bool ipv6) noexcept {
    if (!ipv6) {
        return address[0] == kLoopbackNet;
    }
    if (is_mapped_ipv4(address)) {
        return address[kMappedIpv4Offset] == kLoopbackNet;
    }
    return all_zero(address, 0U, address.size() - 1U) && (address[address.size() - 1U] == 1U);
}

Snapshot take_snapshot(const platform::SystemRoots& roots, const SnapshotOptions& options) {
    Snapshot snapshot{};
    const SocketReader read{options.sockets ? options.sockets : SocketReader{[](const SocketProtocol protocol) {
        return platform::read_inet_sockets(protocol);
    }}};
    snapshot.taken_ns = takt::MonotonicClock::now().time_since_epoch().count();
    Expected<std::vector<InetSocket>> tcp{read(SocketProtocol::kTcp)};
    snapshot.has_tcp = tcp.has_value();
    if (snapshot.has_tcp) {
        snapshot.sockets = tcp.take();
    } else {
        snapshot.tcp_status = tcp.status();
    }
    Expected<std::vector<InetSocket>> udp{read(SocketProtocol::kUdp)};
    snapshot.has_udp = udp.has_value();
    if (snapshot.has_udp) {
        std::vector<InetSocket> more{udp.take()};
        snapshot.sockets.insert(snapshot.sockets.end(), more.begin(), more.end());
    } else {
        snapshot.udp_status = udp.status();
    }
    std::sort(snapshot.sockets.begin(), snapshot.sockets.end(),
              [](const InetSocket& left, const InetSocket& right) noexcept { return left.inode < right.inode; });

    Expected<std::vector<platform::InterfaceCounters>> interfaces{platform::read_net_dev(roots)};
    snapshot.has_interfaces = interfaces.has_value();
    if (snapshot.has_interfaces) {
        for (platform::InterfaceCounters& counters : interfaces.take()) {
            InterfaceSnapshot entry{};
            entry.state = platform::read_operstate(roots, counters.name);
            entry.counters = std::move(counters);
            snapshot.interfaces.push_back(std::move(entry));
        }
    }

    if (!options.processes) {
        return snapshot;
    }
    const Expected<std::vector<std::int32_t>> pids{platform::list_processes(roots)};
    if (!pids.has_value()) {
        return snapshot;
    }
    for (const std::int32_t pid : pids.value()) {
        Expected<std::vector<std::uint64_t>> inodes{platform::read_socket_inodes(roots, pid, options.max_fds)};
        if (!inodes.has_value()) {
            if (inodes.status() == takt::Status::kPermissionDenied) {
                ++snapshot.unreadable_processes;
            }
            continue;
        }
        if (inodes.value().empty()) {
            continue;
        }
        const Expected<platform::ProcessStatus> status{platform::read_process_status(roots, pid)};
        if (!status.has_value()) {
            continue;  // ended meanwhile
        }
        ProcessSockets process{};
        process.pid = pid;
        const Expected<std::vector<std::string>> command{platform::read_cmdline(roots, pid)};
        process.name = command.has_value() ? program_name(command.value(), status.value().name) : status.value().name;
        process.uid = status.value().real_uid;
        process.inodes = inodes.take();
        snapshot.processes.push_back(std::move(process));
    }
    return snapshot;
}

Report build_report(const Snapshot* const first, const Snapshot& second,
                    const Expected<std::vector<platform::LoginRecord>>& logins, const ReportOptions& options) {
    Report report{};
    report.root = options.root;
    report.has_tcp = second.has_tcp;
    report.tcp_status = second.tcp_status;
    report.has_udp = second.has_udp;
    report.udp_status = second.udp_status;
    report.has_interfaces = second.has_interfaces;
    if ((first != nullptr) && (second.taken_ns > first->taken_ns)) {
        report.seconds = static_cast<double>(second.taken_ns - first->taken_ns) / kNanosPerSecond;
    }
    const Snapshot* const earlier{(report.seconds > 0.0) ? first : nullptr};
    const UserNames users{options.accounts};
    classify_sockets(earlier, second, options, users, report);
    count_port_connections(report.ports, report.connections);
    sort_ports(report.ports);
    sort_connections(report.connections);
    report.peers = peers_of(report.connections);
    report.interfaces = interface_usage(earlier, second, report.seconds);
    report.processes = process_usage(earlier, second, report.seconds, users);
    report.has_logins = logins.has_value();
    if (report.has_logins) {
        report.logins = logins_of(logins.value());
    } else {
        report.logins_status = logins.status();
    }
    return report;
}

}  // namespace house::network
