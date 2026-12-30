/// @file close_connection.hpp
/// @brief Closing a TCP connection the person chose (docs/FEATURES.md, 9, item 11; ARCHITECTURE.md 8.3): which one is
///        meant, whether it may be closed, and closing it through sock_diag's SOCK_DESTROY.
///
/// The connection is named by both of its ends, as `network --connections` prints them, and looked up in a fresh
/// snapshot: the list the person read may be old. `close_refusal` is a pure function over that snapshot and this
/// program's parent chain, so tests decide the facts. Closing gives the kernel the socket's cookie, so a socket that
/// took the same addresses meanwhile is never the one closed. Needs root (CAP_NET_ADMIN).

#ifndef HOUSE_FEATURES_NETWORK_CLOSE_CONNECTION_HPP
#define HOUSE_FEATURES_NETWORK_CLOSE_CONNECTION_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "features/network/network.hpp"
#include "platform/expected.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"

namespace house::network {

/// Reads "192.0.2.7:443", "[2001:db8::1]:443" or "[::ffff:192.0.2.7]:443" (as endpoint_text() writes them). The
/// address is kept as address_text() writes it, so the forms of one address compare equal. "*" is refused: a
/// connection has two definite ends.
/// @return kInvalidArgument for anything else (no port, port 0, a host name, an address that does not parse).
[[nodiscard]] Expected<Endpoint> parse_endpoint(std::string_view text);

/// A connection found in a snapshot, with what the person is asked to confirm.
struct CloseTarget final {
    platform::InetSocket socket;
    Endpoint local;
    Endpoint remote;
    std::vector<Owner> owners;  ///< empty when its process could not be seen
};

/// @return the TCP socket of @p snapshot with these ends; false when there is none.
[[nodiscard]] bool find_connection(const Snapshot& snapshot, const Endpoint& local, const Endpoint& remote,
                                   CloseTarget& target);

/// @return why @p target must not be closed, as a sentence; empty when it may be. Refused: a listening socket (a
///         port, not a connection: closing it stops a server), a connection that is already closing (time-wait,
///         which no process holds), and a connection held by this program or by one of its ancestors (@p ancestors:
///         this program's pid, its parent's... up to pid 1), such as the ssh session it runs in.
[[nodiscard]] std::string close_refusal(const CloseTarget& target, const std::vector<std::int32_t>& ancestors);

/// @return this program's pid, then its parent's, up to pid 1 (at most 4096 of them), from /proc.
[[nodiscard]] std::vector<std::int32_t> ancestor_pids(const platform::SystemRoots& roots, std::int32_t self_pid);

/// "the connection 192.0.2.10:40000 -> 198.51.100.1:443 of firefox (pid 500)", for the question and the results.
[[nodiscard]] std::string target_text(const CloseTarget& target);

/// Closes @p target through @p destroy (platform::destroy_socket in the program, a stand-in in tests).
/// @return the sentence to show; @p status: destroy's Status.
using SocketDestroyer = std::function<takt::Status(const platform::InetSocket&)>;
[[nodiscard]] std::string close_connection(const CloseTarget& target, const SocketDestroyer& destroy,
                                           takt::Status& status);

}  // namespace house::network

#endif  // HOUSE_FEATURES_NETWORK_CLOSE_CONNECTION_HPP
