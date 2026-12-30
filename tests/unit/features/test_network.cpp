// The network report: addresses as text, the report of made-up snapshots (ports merged, inbound connections, peers,
// hidden sockets, rates), its text and JSON, a snapshot of a fixture tree, the window's job, and sock_diag's UDP and
// IPv6 messages.

#include <arpa/inet.h>
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/sock_diag.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/columns.hpp"
#include "features/network/network.hpp"
#include "features/network/network_format.hpp"
#include "features/network/network_job.hpp"
#include "features/network/network_watch.hpp"
#include "platform/sock_diag.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace network = house::network;
namespace platform = house::platform;
using house::Expected;
using platform::InetSocket;
using platform::SocketAddress;
using platform::SocketProtocol;
using platform::SocketState;

namespace {

constexpr std::int64_t kTwoSeconds{2000000000};

[[nodiscard]] SocketAddress v4(const std::uint8_t a, const std::uint8_t b, const std::uint8_t c, const std::uint8_t d) {
    SocketAddress address{};
    address[0] = a;
    address[1] = b;
    address[2] = c;
    address[3] = d;
    return address;
}

[[nodiscard]] SocketAddress v6(const std::string& text) {
    SocketAddress address{};
    static_cast<void>(::inet_pton(AF_INET6, text.c_str(), address.data()));
    return address;
}

struct Spec final {
    std::uint64_t inode{0};
    SocketProtocol protocol{SocketProtocol::kTcp};
    SocketAddress local{};
    std::uint16_t local_port{0};
    SocketAddress remote{};
    std::uint16_t remote_port{0};
    SocketState state{SocketState::kEstablished};
    std::uint32_t uid{0};
    bool ipv6{false};
    std::uint64_t acked{0};
    std::uint64_t received{0};
};

[[nodiscard]] Spec make(const std::uint64_t inode, const SocketProtocol protocol, const SocketAddress& local,
                        const std::uint16_t local_port, const SocketAddress& remote, const std::uint16_t remote_port,
                        const SocketState state, const std::uint32_t uid = 0U, const bool ipv6 = false,
                        const std::uint64_t acked = 0U, const std::uint64_t received = 0U) {
    Spec spec{};
    spec.inode = inode;
    spec.protocol = protocol;
    spec.local = local;
    spec.local_port = local_port;
    spec.remote = remote;
    spec.remote_port = remote_port;
    spec.state = state;
    spec.uid = uid;
    spec.ipv6 = ipv6;
    spec.acked = acked;
    spec.received = received;
    return spec;
}

[[nodiscard]] InetSocket socket_of(const Spec& spec) {
    InetSocket socket{};
    socket.inode = spec.inode;
    socket.protocol = spec.protocol;
    socket.ipv6 = spec.ipv6;
    socket.local_address = spec.local;
    socket.local_port = spec.local_port;
    socket.remote_address = spec.remote;
    socket.remote_port = spec.remote_port;
    socket.state = static_cast<std::uint8_t>(spec.state);
    socket.uid = spec.uid;
    socket.listening = (spec.protocol == SocketProtocol::kTcp) ? (spec.state == SocketState::kListen)
                                                               : (spec.state == SocketState::kClose);
    socket.has_bytes = spec.protocol == SocketProtocol::kTcp;
    socket.bytes_acked = spec.acked;
    socket.bytes_received = spec.received;
    return socket;
}

/// A server: sshd on 22 (IPv4 and IPv6) with two connections from one address, nginx on 80 in two processes,
/// a resolver on 127.0.0.53:53 (UDP), firefox connected out, a closing connection, and a loopback connection of
/// another user whose process is not seen. @p traffic: firefox's bytes so far.
[[nodiscard]] network::Snapshot server(const std::int64_t taken_ns, const std::uint64_t traffic,
                                       const std::uint64_t eth0_received) {
    network::Snapshot snapshot{};
    snapshot.taken_ns = taken_ns;
    snapshot.has_tcp = true;
    snapshot.has_udp = true;
    const SocketAddress any{};
    const SocketAddress here{v4(192, 0, 2, 10)};
    const SocketAddress visitor{v4(203, 0, 113, 9)};
    const SocketAddress web{v4(198, 51, 100, 1)};
    const SocketAddress loopback{v4(127, 0, 0, 1)};
    std::vector<Spec> specs{};
    specs.push_back(make(10U, SocketProtocol::kTcp, any, 22U, any, 0U, SocketState::kListen, 0U, false, 0U, 0U));
    specs.push_back(make(11U, SocketProtocol::kTcp, any, 22U, any, 0U, SocketState::kListen, 0U, true, 0U, 0U));
    specs.push_back(make(12U, SocketProtocol::kTcp, here, 22U, visitor, 50000U, SocketState::kEstablished, 0U));
    specs.push_back(make(13U, SocketProtocol::kTcp, here, 22U, visitor, 50001U, SocketState::kEstablished, 0U));
    specs.push_back(make(14U, SocketProtocol::kTcp, here, 40000U, web, 443U, SocketState::kEstablished, 1000U, false,
                         traffic, traffic * 2U));
    specs.push_back(make(15U, SocketProtocol::kUdp, v4(127, 0, 0, 53), 53U, any, 0U, SocketState::kClose, 101U, false));
    specs.push_back(make(0U, SocketProtocol::kTcp, here, 40001U, web, 443U, SocketState::kTimeWait, 0U));
    specs.push_back(make(16U, SocketProtocol::kTcp, any, 80U, any, 0U, SocketState::kListen, 0U));
    specs.push_back(
        make(17U, SocketProtocol::kTcp, loopback, 41000U, loopback, 5432U, SocketState::kEstablished, 999U));
    for (const Spec& spec : specs) {
        snapshot.sockets.push_back(socket_of(spec));
    }
    std::sort(snapshot.sockets.begin(), snapshot.sockets.end(),
              [](const InetSocket& left, const InetSocket& right) { return left.inode < right.inode; });
    snapshot.processes.push_back(network::ProcessSockets{200, "sshd", 0U, {10U, 11U, 12U, 13U}});
    snapshot.processes.push_back(network::ProcessSockets{300, "nginx", 0U, {16U}});
    snapshot.processes.push_back(network::ProcessSockets{301, "nginx", 33U, {16U}});
    snapshot.processes.push_back(network::ProcessSockets{500, "firefox", 1000U, {14U, 9999U}});
    snapshot.processes.push_back(network::ProcessSockets{600, "systemd-resolve", 101U, {15U}});
    snapshot.processes.push_back(network::ProcessSockets{700, "dbus-daemon", 0U, {9998U}});  // Unix sockets only
    snapshot.has_interfaces = true;
    network::InterfaceSnapshot eth0{};
    eth0.counters.name = "eth0";
    eth0.counters.received_bytes = eth0_received;
    eth0.counters.sent_bytes = 100U;
    eth0.state = "up";
    network::InterfaceSnapshot lo{};
    lo.counters.name = "lo";
    lo.state = "unknown";
    snapshot.interfaces = {eth0, lo};
    return snapshot;
}

[[nodiscard]] network::ReportOptions user_options() {
    network::ReportOptions options{};
    options.uid = 1000U;
    options.accounts = {platform::Account{"root", 0U, 0U, "/root", ""},
                        platform::Account{"alice", 1000U, 1000U, "/home/alice", ""}};
    return options;
}

[[nodiscard]] Expected<std::vector<platform::LoginRecord>> two_logins() {
    std::vector<platform::LoginRecord> records{};
    records.push_back(platform::LoginRecord{"bob", "pts/1", "203.0.113.9", 0, 1700000500});
    records.push_back(platform::LoginRecord{"alice", "tty1", "", 0, 1700000000});
    return Expected<std::vector<platform::LoginRecord>>::success(std::move(records));
}

[[nodiscard]] bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

[[nodiscard]] bool make_folders(const std::string& path) {
    bool ok{true};
    for (std::size_t index{1U}; ok && (index <= path.size()); ++index) {
        if ((index == path.size()) || (path[index] == '/')) {
            const std::string part{path.substr(0U, index)};
            ok = (::mkdir(part.c_str(), 0700) == 0) || (errno == EEXIST);
        }
    }
    return ok;
}

[[nodiscard]] bool put(const std::string& path, const std::string& text) {
    if (!make_folders(path.substr(0U, path.rfind('/')))) {
        return false;
    }
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    if (ok) {
        ok = (std::fwrite(text.data(), 1U, text.size(), stream) == text.size());
        ok = (std::fclose(stream) == 0) && ok;
    }
    return ok;
}

void append_message(std::vector<std::uint8_t>& datagram, const std::uint16_t type,
                    const std::vector<std::uint8_t>& payload) {
    nlmsghdr header{};
    header.nlmsg_len = static_cast<std::uint32_t>(NLMSG_LENGTH(payload.size()));
    header.nlmsg_type = type;
    const std::size_t start{datagram.size()};
    datagram.resize(start + NLMSG_ALIGN(header.nlmsg_len));
    std::memcpy(datagram.data() + start, &header, sizeof(header));
    std::memcpy(datagram.data() + start + NLMSG_HDRLEN, payload.data(), payload.size());
}

}  // namespace

TEST_CASE(addresses_read_as_people_write_them) {
    CHECK(network::address_text(v4(192, 0, 2, 7), false) == "192.0.2.7");
    CHECK(network::address_text(SocketAddress{}, false) == "*");
    CHECK(network::address_text(SocketAddress{}, true) == "*");
    CHECK(network::address_text(v6("2001:db8::1"), true) == "2001:db8::1");
    CHECK(network::address_text(v6("::ffff:198.51.100.4"), true) == "198.51.100.4");
    CHECK(network::is_loopback(v4(127, 0, 0, 53), false));
    CHECK(!network::is_loopback(v4(192, 0, 2, 7), false));
    CHECK(network::is_loopback(v6("::1"), true));
    CHECK(network::is_loopback(v6("::ffff:127.0.0.1"), true));
    CHECK(!network::is_loopback(v6("2001:db8::1"), true));
    CHECK(network::endpoint_text(network::Endpoint{"2001:db8::1", 443U}) == "[2001:db8::1]:443");
    CHECK(network::endpoint_text(network::Endpoint{"*", 22U}) == "*:22");
    CHECK(network::state_name(static_cast<std::uint8_t>(SocketState::kTimeWait)) == "time-wait");
    CHECK(network::state_name(200U) == "unknown");
    CHECK(network::program_name({"/usr/lib/code/node", "--inspect"}, "MainThread") == "node");
    CHECK(network::program_name({"sshd: alice [priv]"}, "sshd") == "sshd");
    CHECK(network::program_name({"nginx: worker process"}, "nginx") == "nginx");
    CHECK(network::program_name({}, "kworker/0:1") == "kworker/0:1");
    CHECK(network::program_name({""}, "comm") == "comm");
}

TEST_CASE(report_lists_ports_with_their_programs) {
    const network::Snapshot now{server(kTwoSeconds, 3000U, 5000U)};
    const network::Report report{network::build_report(nullptr, now, two_logins(), user_options())};
    // sshd's IPv4 and IPv6 sockets on every address are one row.
    REQUIRE(report.ports.size() == 3U);
    CHECK(report.ports[0].local.port == 22U);
    CHECK(report.ports[0].local.address == "*");
    CHECK(report.ports[0].user == "root");
    REQUIRE(report.ports[0].owners.size() == 1U);
    CHECK(report.ports[0].owners[0].name == "sshd");
    CHECK(report.ports[0].connections == 2U);
    CHECK(report.ports[1].local.port == 53U);
    CHECK(report.ports[1].protocol == SocketProtocol::kUdp);
    CHECK(report.ports[1].loopback);
    CHECK(report.ports[1].user == "101");  // no account of that uid
    CHECK(report.ports[2].local.port == 80U);
    CHECK(report.ports[2].owners.size() == 2U);
    CHECK(network::owners_text(report.ports[2].owners) == "nginx (pids 300, 301)");
    CHECK(network::owners_text({}) == "-");
}

TEST_CASE(report_tells_connections_in_from_out_and_counts_hidden_ones) {
    const network::Snapshot now{server(kTwoSeconds, 3000U, 5000U)};
    const network::Report report{network::build_report(nullptr, now, two_logins(), user_options())};
    CHECK(report.time_wait == 1U);
    REQUIRE(report.connections.size() == 4U);
    // Other machines first, by program (firefox, sshd, sshd), then the loopback one, whose program is unseen.
    CHECK(report.connections[0].owners[0].name == "firefox");
    CHECK(!report.connections[0].inbound);
    CHECK(report.connections[0].user == "alice");
    CHECK(report.connections[1].owners[0].name == "sshd");
    CHECK(report.connections[1].inbound);
    CHECK(report.connections[3].owners.empty());
    CHECK(report.connections[3].loopback);
    // The database connection belongs to uid 999 and no process holding it was seen.
    CHECK(report.hidden_sockets == 1U);
    REQUIRE(report.peers.size() == 1U);
    CHECK(report.peers[0].address == "203.0.113.9");
    CHECK(report.peers[0].connections == 2U);
    CHECK(report.peers[0].ports == (std::vector<std::uint16_t>{22U}));
    CHECK(report.peers[0].programs == (std::vector<std::string>{"sshd"}));
    // Oldest login first.
    REQUIRE(report.logins.size() == 2U);
    CHECK(report.logins[0].user == "alice");

    network::ReportOptions all{user_options()};
    all.all = true;
    CHECK(network::build_report(nullptr, now, two_logins(), all).connections.size() == 5U);
    network::ReportOptions root{user_options()};
    root.root = true;
    CHECK(network::build_report(nullptr, now, two_logins(), root).hidden_sockets == 0U);
}

TEST_CASE(report_has_rates_between_two_snapshots) {
    const network::Snapshot then{server(0, 1000U, 1000U)};
    const network::Snapshot now{server(kTwoSeconds, 3000U, 5000U)};
    const network::Report report{network::build_report(&then, now, two_logins(), user_options())};
    CHECK(report.seconds > 1.9);
    REQUIRE(!report.processes.empty());
    // firefox moved 2000 bytes out and 4000 in over two seconds; it comes first, as the busiest.
    CHECK(report.processes[0].name == "firefox");
    CHECK(report.processes[0].has_rates);
    CHECK(report.processes[0].sent_per_second == 1000U);
    CHECK(report.processes[0].received_per_second == 2000U);
    CHECK(report.processes[0].connections == 1U);
    // dbus-daemon has Unix sockets only: not listed.
    for (const network::ProcessUsage& process : report.processes) {
        CHECK(process.name != "dbus-daemon");
    }
    REQUIRE(report.connections[0].has_rate);
    CHECK(report.connections[0].bytes_per_second == 3000U);
    REQUIRE(report.interfaces.size() == 2U);
    CHECK(report.interfaces[0].name == "eth0");
    CHECK(report.interfaces[0].received_per_second == 2000U);
    CHECK(report.interfaces[0].state == "up");

    // One snapshot: no rates anywhere.
    const network::Report single{network::build_report(nullptr, now, two_logins(), user_options())};
    CHECK(!single.processes.empty());
    CHECK(!single.processes[0].has_rates);
    CHECK(!single.interfaces[0].has_rates);
}

TEST_CASE(report_text_and_json_show_the_chosen_sections) {
    const network::Snapshot then{server(0, 1000U, 1000U)};
    const network::Snapshot now{server(kTwoSeconds, 3000U, 5000U)};
    const network::Report report{network::build_report(&then, now, two_logins(), user_options())};
    const std::string text{network::render_text(report, network::Sections{}, 10U, 1700003600)};
    CHECK(contains(text, "Interfaces"));
    CHECK(contains(text, "Ports in use"));
    CHECK(contains(text, "sshd (pid 200)"));
    CHECK(contains(text, "every address"));
    CHECK(contains(text, "(this machine only)"));
    CHECK(contains(text, "203.0.113.9"));
    CHECK(contains(text, "Logged in"));
    CHECK(contains(text, "1 h 0 min"));  // alice, an hour ago
    CHECK(contains(text, "run it as root"));
    CHECK(contains(text, "--all lists them"));

    network::Sections ports{};
    ports.ports = true;
    const std::string only{network::render_text(report, ports, 1U, 0)};
    CHECK(contains(only, "Ports in use"));
    CHECK(!contains(only, "Interfaces"));
    CHECK(contains(only, "and 2 more"));

    const std::string json{network::render_json(report, network::Sections{}, 10U)};
    CHECK(contains(json, "\"schema\": 1"));
    CHECK(contains(json, "\"ports\""));
    CHECK(contains(json, "\"peers\""));
    CHECK(contains(json, "\"logins\""));
    CHECK(contains(json, "\"hidden_sockets\": 1"));
    CHECK(contains(json, "\"received_per_second\""));
    const std::string who{network::render_json(report, network::Sections{false, false, false, true}, 10U)};
    CHECK(!contains(who, "\"protocol\""));  // no port or connection rows
    CHECK(contains(who, "\"peers\""));
}

TEST_CASE(snapshot_maps_sockets_to_the_processes_of_a_fixture_tree) {
    const test::TempDirectory folder{};
    REQUIRE(put(folder.path() + "/proc/200/status", "Name:\tsshd\nUid:\t0\t0\t0\t0\n"));
    REQUIRE(make_folders(folder.path() + "/proc/200/fd"));
    REQUIRE(::symlink("socket:[10]", (folder.path() + "/proc/200/fd/3").c_str()) == 0);
    REQUIRE(::symlink("/dev/null", (folder.path() + "/proc/200/fd/0").c_str()) == 0);
    REQUIRE(put(folder.path() + "/proc/201/status", "Name:\tquiet\nUid:\t0\t0\t0\t0\n"));
    REQUIRE(make_folders(folder.path() + "/proc/201/fd"));
    REQUIRE(put(folder.path() + "/proc/net/dev", "h1\nh2\n  eth0: 10 1 0 0 0 0 0 0 20 2 0 0 0 0 0 0\n"));
    network::SnapshotOptions options{};
    options.sockets = [](const SocketProtocol protocol) {
        std::vector<InetSocket> sockets{};
        if (protocol == SocketProtocol::kTcp) {
            sockets.push_back(socket_of(
                make(10U, SocketProtocol::kTcp, SocketAddress{}, 22U, SocketAddress{}, 0U, SocketState::kListen)));
            return Expected<std::vector<InetSocket>>::success(std::move(sockets));
        }
        return Expected<std::vector<InetSocket>>::failure(takt::Status::kNotSupported);
    };
    const network::Snapshot snapshot{network::take_snapshot(platform::SystemRoots{folder.path()}, options)};
    CHECK(snapshot.has_tcp);
    CHECK(!snapshot.has_udp);
    CHECK(snapshot.udp_status == takt::Status::kNotSupported);
    REQUIRE(snapshot.processes.size() == 1U);
    CHECK(snapshot.processes[0].pid == 200);
    CHECK(snapshot.processes[0].name == "sshd");
    CHECK(snapshot.processes[0].inodes == (std::vector<std::uint64_t>{10U}));
    REQUIRE(snapshot.interfaces.size() == 1U);
    CHECK(snapshot.interfaces[0].counters.sent_bytes == 20U);

    const network::Report report{network::build_report(
        nullptr, snapshot, Expected<std::vector<platform::LoginRecord>>::failure(takt::Status::kNotFound),
        network::ReportOptions{})};
    CHECK(!report.has_logins);
    const std::string text{network::render_text(report, network::Sections{}, 10U, 0)};
    CHECK(contains(text, "no UDP table"));
    CHECK(contains(text, "keeps no login records"));
}

TEST_CASE(job_reports_rates_from_its_second_refresh) {
    const test::TempDirectory folder{};
    REQUIRE(put(folder.path() + "/proc/net/dev", "h1\nh2\n  eth0: 10 1 0 0 0 0 0 0 20 2 0 0 0 0 0 0\n"));
    REQUIRE(put(folder.path() + "/etc/passwd", "root:x:0:0:root:/root:/bin/sh\n"));
    const std::shared_ptr<std::atomic<std::uint64_t>> calls{std::make_shared<std::atomic<std::uint64_t>>(0U)};
    network::JobSources sources{};
    sources.roots = platform::SystemRoots{folder.path()};
    sources.sockets = [calls](const SocketProtocol protocol) {
        std::vector<InetSocket> sockets{};
        if (protocol == SocketProtocol::kTcp) {
            const std::uint64_t call{calls->fetch_add(1U) + 1U};
            sockets.push_back(socket_of(make(14U, SocketProtocol::kTcp, v4(192, 0, 2, 10), 40000U, v4(198, 51, 100, 1),
                                             443U, SocketState::kEstablished, 0U, false, call * 1000U, call * 1000U)));
        }
        return Expected<std::vector<InetSocket>>::success(std::move(sockets));
    };
    sources.logins = []() { return Expected<std::vector<platform::LoginRecord>>::failure(takt::Status::kNotFound); };
    network::NetworkJob job{std::move(sources), 0U, true};
    for (std::uint32_t round{1U}; round <= 2U; ++round) {
        REQUIRE(job.refresh(false));
        for (std::uint32_t wait{0U}; (wait < 500U) && job.busy(); ++wait) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        REQUIRE(!job.busy());
        CHECK(job.view().refreshes == round);
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
    const network::JobView view{job.view()};
    CHECK(view.report.seconds > 0.0);
    REQUIRE(view.report.connections.size() == 1U);
    CHECK(view.report.connections[0].has_rate);
    CHECK(view.report.connections[0].user == "root");
}

TEST_CASE(sock_diag_reads_udp_and_ipv6_messages) {
    inet_diag_msg message{};
    message.idiag_family = AF_INET6;
    message.idiag_state = static_cast<std::uint8_t>(SocketState::kClose);
    message.idiag_inode = 4321U;
    message.idiag_uid = 101U;
    message.id.idiag_sport = htons(5353U);
    const SocketAddress local{v6("2001:db8::5")};
    std::memcpy(&message.id.idiag_src[0], local.data(), local.size());
    std::vector<std::uint8_t> payload(sizeof(message));
    std::memcpy(payload.data(), &message, sizeof(message));
    std::vector<std::uint8_t> datagram{};
    append_message(datagram, SOCK_DIAG_BY_FAMILY, payload);
    std::vector<InetSocket> sockets{};
    bool done{false};
    CHECK(platform::parse_sock_diag(takt::Span<const std::uint8_t>{datagram.data(), datagram.size()}, sockets, done,
                                    SocketProtocol::kUdp) == takt::Status::kOk);
    REQUIRE(sockets.size() == 1U);
    CHECK(sockets[0].protocol == SocketProtocol::kUdp);
    CHECK(sockets[0].ipv6);
    CHECK(sockets[0].listening);  // bound, unconnected: how a UDP server waits
    CHECK(sockets[0].local_port == 5353U);
    CHECK(sockets[0].local_address == local);
    CHECK(network::address_text(sockets[0].local_address, true) == "2001:db8::5");

    const Expected<std::vector<InetSocket>> live{platform::read_inet_sockets(SocketProtocol::kUdp)};
    CHECK((live.has_value() || (live.status() == takt::Status::kNotSupported) ||
           (live.status() == takt::Status::kPermissionDenied)));
}

TEST_CASE(watch_sample_adds_up_everything_but_the_loopback) {
    const network::Snapshot then{server(0, 1000U, 1000U)};
    network::Snapshot now{server(kTwoSeconds, 3000U, 5000U)};
    now.interfaces[1].counters.received_bytes = 1000000U;  // lo: this machine talking to itself, not counted
    const network::Report report{network::build_report(&then, now, two_logins(), user_options())};
    const network::WatchSample sample{network::watch_sample(report, 1700000000, 1U)};
    CHECK(network::is_loopback_interface("lo"));
    CHECK(!network::is_loopback_interface("eth0"));
    CHECK(sample.received_per_second == 2000U);  // eth0's 4000 bytes over two seconds
    CHECK(sample.connections == 3U);             // firefox's and sshd's two; not the loopback one
    CHECK(sample.inbound == 2U);
    CHECK(sample.listening == 3U);
    CHECK(sample.hidden_sockets == 1U);
    REQUIRE(sample.processes.size() == 1U);  // the top one asked for
    CHECK(sample.processes[0].name == "firefox");

    const std::string line{network::render_watch_line(sample)};
    CHECK(contains(line, "2023-11-14T22:13:20Z"));
    CHECK(contains(line, "in 2.0 KiB/s"));
    CHECK(contains(line, "busiest: firefox (pid 500)"));
    const std::string json{network::render_watch_json(sample)};
    CHECK(json.find('\n') == std::string::npos);  // one line: JSON Lines
    CHECK(contains(json, "\"received_per_second\":2000"));
    CHECK(contains(json, "\"connections\":3"));

    network::WatchHistory history{};
    history.add(sample);
    const std::string screen{network::render_watch_screen(sample, history, 1U, 0U)};
    CHECK(contains(screen, "live"));
    CHECK(contains(screen, "peak 2.0 KiB/s"));
    CHECK(contains(screen, "Busiest programs"));
    CHECK(contains(screen, "run it as root"));
}

TEST_CASE(watch_history_keeps_the_last_two_minutes) {
    network::WatchHistory history{};
    network::WatchSample sample{};
    for (std::uint64_t index{0U}; index < (network::kWatchHistory + 10U); ++index) {
        sample.received_per_second = index;
        sample.sent_per_second = 2U * index;
        history.add(sample);
    }
    CHECK(history.received().size() == network::kWatchHistory);
    CHECK(history.received().front() == 10U);  // the oldest ten were dropped
    CHECK(history.peak_received() == (network::kWatchHistory + 9U));
    CHECK(history.peak_sent() == (2U * (network::kWatchHistory + 9U)));
    CHECK(network::WatchHistory{}.peak_received() == 0U);
}

TEST_CASE(sparklines_and_cut_lines_fit_the_terminal) {
    CHECK(house::core::sparkline({0U, 50U, 100U}, 10U) == "▁▄█");
    CHECK(house::core::sparkline({0U, 0U}, 10U) == "▁▁");         // nothing moved: the lowest block
    CHECK(house::core::sparkline({1U, 2U, 3U, 4U}, 2U) == "▆█");  // only the newest that fit
    CHECK(house::core::sparkline({}, 10U).empty());
    CHECK(house::core::cut_lines("abcdef\nxy", 3U) == "abc\nxy");
    CHECK(house::core::cut_lines("▁▂▃▄\nab", 2U) == "▁▂\nab");  // characters, not bytes
    CHECK(house::core::cut_lines("abc", 0U) == "abc");
}
