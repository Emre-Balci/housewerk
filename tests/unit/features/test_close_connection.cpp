// Closing a chosen connection: reading the two ends, finding the socket, what is refused, the message for each answer
// of the kernel, the SOCK_DESTROY request, and the parent chain from a fixture /proc.

#include <arpa/inet.h>
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/sock_diag.h>
#include <sys/stat.h>

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "features/network/close_connection.hpp"
#include "platform/sock_diag.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace network = house::network;
namespace platform = house::platform;
using platform::InetSocket;
using platform::SocketAddress;
using platform::SocketState;

namespace {

[[nodiscard]] SocketAddress v4(const std::uint8_t a, const std::uint8_t b, const std::uint8_t c, const std::uint8_t d) {
    SocketAddress address{};
    address[0] = a;
    address[1] = b;
    address[2] = c;
    address[3] = d;
    return address;
}

[[nodiscard]] InetSocket tcp(const std::uint64_t inode, const SocketAddress& local, const std::uint16_t local_port,
                             const SocketAddress& remote, const std::uint16_t remote_port, const SocketState state) {
    InetSocket socket{};
    socket.inode = inode;
    socket.local_address = local;
    socket.local_port = local_port;
    socket.remote_address = remote;
    socket.remote_port = remote_port;
    socket.state = static_cast<std::uint8_t>(state);
    socket.listening = state == SocketState::kListen;
    socket.cookie = {0x1234U, 0x5678U};
    return socket;
}

/// sshd on 22 with this program's own session (pid 200) and another user's (pid 210), firefox out, a closing one.
[[nodiscard]] network::Snapshot machine() {
    network::Snapshot snapshot{};
    const SocketAddress here{v4(192, 0, 2, 10)};
    snapshot.sockets.push_back(tcp(10U, SocketAddress{}, 22U, SocketAddress{}, 0U, SocketState::kListen));
    snapshot.sockets.push_back(tcp(11U, here, 22U, v4(203, 0, 113, 9), 50000U, SocketState::kEstablished));
    snapshot.sockets.push_back(tcp(12U, here, 22U, v4(203, 0, 113, 7), 41000U, SocketState::kEstablished));
    snapshot.sockets.push_back(tcp(14U, here, 40000U, v4(198, 51, 100, 1), 443U, SocketState::kEstablished));
    snapshot.sockets.push_back(tcp(0U, here, 40001U, v4(198, 51, 100, 1), 443U, SocketState::kTimeWait));
    snapshot.processes.push_back(network::ProcessSockets{100, "sshd", 0U, {10U}});
    snapshot.processes.push_back(network::ProcessSockets{200, "sshd", 0U, {11U}});
    snapshot.processes.push_back(network::ProcessSockets{210, "sshd", 0U, {12U}});
    snapshot.processes.push_back(network::ProcessSockets{500, "firefox", 1000U, {14U}});
    return snapshot;
}

[[nodiscard]] network::Endpoint endpoint(const std::string& text) {
    const house::Expected<network::Endpoint> parsed{network::parse_endpoint(text)};
    return parsed.has_value() ? parsed.value() : network::Endpoint{};
}

[[nodiscard]] bool put(const std::string& path, const std::string& text) {
    const std::string folder{path.substr(0U, path.rfind('/'))};
    for (std::size_t slash{folder.find('/', 1U)}; slash != std::string::npos; slash = folder.find('/', slash + 1U)) {
        static_cast<void>(::mkdir(folder.substr(0U, slash).c_str(), 0700));
    }
    static_cast<void>(::mkdir(folder.c_str(), 0700));
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    if (ok) {
        ok = (std::fwrite(text.data(), 1U, text.size(), stream) == text.size());
        ok = (std::fclose(stream) == 0) && ok;
    }
    return ok;
}

[[nodiscard]] std::string stat_of(const std::int32_t pid, const std::int32_t ppid) {
    return std::to_string(pid) + " (p) S " + std::to_string(ppid) +
           " 1 1 0 -1 0 0 0 0 0 1 1 0 0 20 0 1 0 5000 1000000 100 0 0 0\n";
}

}  // namespace

TEST_CASE(close_reads_both_ends_as_the_connections_table_writes_them) {
    CHECK(endpoint("192.0.2.10:40000").address == "192.0.2.10");
    CHECK(endpoint("192.0.2.10:40000").port == 40000U);
    CHECK(endpoint("[2001:db8::1]:443").address == "2001:db8::1");
    CHECK(endpoint("[::ffff:192.0.2.10]:22").address == "192.0.2.10");  // the same address as its IPv4 form
    for (const char* const bad : {"192.0.2.10", "192.0.2.10:0", "192.0.2.10:70000", "*:22", "example.com:80",
                                  "2001:db8::1:443", "[2001:db8::1]443", ":22", ""}) {
        CHECK(!network::parse_endpoint(bad).has_value());
    }
}

TEST_CASE(close_finds_the_chosen_connection_and_its_program) {
    const network::Snapshot snapshot{machine()};
    network::CloseTarget target{};
    REQUIRE(network::find_connection(snapshot, endpoint("192.0.2.10:40000"), endpoint("198.51.100.1:443"), target));
    CHECK(target.socket.inode == 14U);
    REQUIRE(target.owners.size() == 1U);
    CHECK(target.owners[0].name == "firefox");
    CHECK(network::close_refusal(target, {300, 250, 1}).empty());
    CHECK(network::target_text(target) == "the connection 192.0.2.10:40000 -> 198.51.100.1:443 of firefox (pid 500)");
    // The ends must match exactly, in order.
    CHECK(!network::find_connection(snapshot, endpoint("198.51.100.1:443"), endpoint("192.0.2.10:40000"), target));
    CHECK(!network::find_connection(snapshot, endpoint("192.0.2.10:40000"), endpoint("198.51.100.1:444"), target));
}

TEST_CASE(close_refuses_ports_closing_connections_and_its_own_session) {
    const network::Snapshot snapshot{machine()};
    const std::vector<std::int32_t> ancestors{300, 250, 200, 1};  // this program, its shell, the session's sshd, init
    network::CloseTarget target{};
    REQUIRE(network::find_connection(snapshot, endpoint("192.0.2.10:22"), endpoint("203.0.113.9:50000"), target));
    CHECK(network::close_refusal(target, ancestors).find("cut you off") != std::string::npos);
    // Another user's ssh session may be closed.
    REQUIRE(network::find_connection(snapshot, endpoint("192.0.2.10:22"), endpoint("203.0.113.7:41000"), target));
    CHECK(network::close_refusal(target, ancestors).empty());
    REQUIRE(network::find_connection(snapshot, endpoint("192.0.2.10:40001"), endpoint("198.51.100.1:443"), target));
    CHECK(network::close_refusal(target, ancestors).find("already closing") != std::string::npos);
    // A listening socket is not a connection: its remote end is "*", which a chosen end can never be; and if it were
    // asked for directly, it is refused.
    network::CloseTarget port{};
    port.socket = snapshot.sockets[0];
    CHECK(network::close_refusal(port, ancestors).find("port") != std::string::npos);
}

TEST_CASE(close_says_what_the_kernel_answered) {
    const network::Snapshot snapshot{machine()};
    network::CloseTarget target{};
    REQUIRE(network::find_connection(snapshot, endpoint("192.0.2.10:40000"), endpoint("198.51.100.1:443"), target));
    InetSocket given{};
    takt::Status status{takt::Status::kSystemError};
    const std::string closed{network::close_connection(
        target,
        [&given](const InetSocket& socket) {
            given = socket;
            return takt::Status::kOk;
        },
        status)};
    CHECK(status == takt::Status::kOk);
    CHECK(given.cookie == (std::array<std::uint32_t, 2U>{0x1234U, 0x5678U}));  // the socket's identity goes along
    CHECK(closed.find("Closed the connection") != std::string::npos);
    CHECK(closed.find("may connect again") != std::string::npos);
    struct Answer final {
        takt::Status answer;
        const char* words;
    };
    const std::array<Answer, 4U> answers{{{takt::Status::kNotFound, "another took its addresses"},
                                          {takt::Status::kPermissionDenied, "only root"},
                                          {takt::Status::kNotSupported, "CONFIG_INET_DIAG_DESTROY"},
                                          {takt::Status::kTimeout, "Not closed"}}};
    for (const Answer& answer : answers) {
        const std::string text{network::close_connection(
            target, [&answer](const InetSocket& /*socket*/) { return answer.answer; }, status)};
        CHECK(status == answer.answer);
        CHECK(text.find(answer.words) != std::string::npos);
    }
}

TEST_CASE(close_sends_sock_destroy_with_the_sockets_identity) {
    InetSocket socket{tcp(14U, v4(192, 0, 2, 10), 40000U, v4(198, 51, 100, 1), 443U, SocketState::kEstablished)};
    socket.interface_index = 3U;
    const std::vector<std::uint8_t> bytes{platform::destroy_request(socket)};
    REQUIRE(bytes.size() == (sizeof(nlmsghdr) + sizeof(inet_diag_req_v2)));
    nlmsghdr header{};
    std::memcpy(&header, bytes.data(), sizeof(header));
    CHECK(header.nlmsg_type == SOCK_DESTROY);
    CHECK((header.nlmsg_flags & NLM_F_ACK) != 0);
    inet_diag_req_v2 request{};
    std::memcpy(&request, bytes.data() + NLMSG_HDRLEN, sizeof(request));
    CHECK(request.sdiag_family == AF_INET);
    CHECK(request.sdiag_protocol == IPPROTO_TCP);
    CHECK(ntohs(request.id.idiag_sport) == 40000U);
    CHECK(ntohs(request.id.idiag_dport) == 443U);
    CHECK(request.id.idiag_if == 3U);
    CHECK(request.id.idiag_cookie[0] == 0x1234U);
    CHECK(request.id.idiag_cookie[1] == 0x5678U);
    std::array<std::uint8_t, 4U> remote{};
    std::memcpy(remote.data(), &request.id.idiag_dst[0], remote.size());
    CHECK(remote == (std::array<std::uint8_t, 4U>{198U, 51U, 100U, 1U}));
}

TEST_CASE(close_walks_the_parent_chain_up_to_init) {
    const test::TempDirectory folder{};
    REQUIRE(put(folder.path() + "/proc/300/stat", stat_of(300, 250)));
    REQUIRE(put(folder.path() + "/proc/250/stat", stat_of(250, 200)));
    REQUIRE(put(folder.path() + "/proc/200/stat", stat_of(200, 1)));
    const std::vector<std::int32_t> chain{network::ancestor_pids(platform::SystemRoots{folder.path()}, 300)};
    CHECK(chain == (std::vector<std::int32_t>{300, 250, 200, 1}));
    // A parent that cannot be read ends the chain there.
    CHECK(network::ancestor_pids(platform::SystemRoots{folder.path()}, 400) == (std::vector<std::int32_t>{400}));
}
