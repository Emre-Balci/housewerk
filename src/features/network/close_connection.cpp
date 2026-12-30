#include "features/network/close_connection.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>

#include <algorithm>
#include <string>

#include "core/text.hpp"
#include "features/network/network_format.hpp"
#include "platform/proc.hpp"
#include "takt/protocol/text.hpp"

namespace house::network {

using core::fill;
using core::tr;

namespace {

/// The parent chain of any real system is far shorter; this bounds the walk against a cycle in a fixture.
constexpr std::size_t kMaxAncestors{4096U};
constexpr std::int32_t kInit{1};

[[nodiscard]] bool parse_port(const std::string_view text, std::uint16_t& port) noexcept {
    const takt::Result<std::uint16_t> value{
        takt::parse_unsigned<std::uint16_t>(takt::Span<const char>{text.data(), text.size()})};
    if (!value.has_value() || (value.value() == 0U)) {
        return false;
    }
    port = value.value();
    return true;
}

}  // namespace

Expected<Endpoint> parse_endpoint(const std::string_view text) {
    std::string_view address{};
    std::string_view port{};
    if (!text.empty() && (text.front() == '[')) {
        const std::size_t close{text.find("]:")};
        if (close == std::string_view::npos) {
            return Expected<Endpoint>::failure(takt::Status::kInvalidArgument);
        }
        address = text.substr(1U, close - 1U);
        port = text.substr(close + 2U);
    } else {
        const std::size_t colon{text.rfind(':')};
        if ((colon == std::string_view::npos) || (text.find(':') != colon)) {
            return Expected<Endpoint>::failure(takt::Status::kInvalidArgument);  // IPv6 needs its brackets
        }
        address = text.substr(0U, colon);
        port = text.substr(colon + 1U);
    }
    Endpoint endpoint{};
    platform::SocketAddress bytes{};
    const std::string address_text_given{address};
    bool ipv6{false};
    if (::inet_pton(AF_INET, address_text_given.c_str(), bytes.data()) == 1) {
        ipv6 = false;
    } else if (::inet_pton(AF_INET6, address_text_given.c_str(), bytes.data()) == 1) {
        ipv6 = true;
    } else {
        return Expected<Endpoint>::failure(takt::Status::kInvalidArgument);
    }
    endpoint.address = address_text(bytes, ipv6);
    if ((endpoint.address == "*") || !parse_port(port, endpoint.port)) {
        return Expected<Endpoint>::failure(takt::Status::kInvalidArgument);
    }
    return Expected<Endpoint>::success(std::move(endpoint));
}

bool find_connection(const Snapshot& snapshot, const Endpoint& local, const Endpoint& remote, CloseTarget& target) {
    for (const platform::InetSocket& socket : snapshot.sockets) {
        if ((socket.protocol != platform::SocketProtocol::kTcp) || (socket.local_port != local.port) ||
            (socket.remote_port != remote.port)) {
            continue;
        }
        if ((address_text(socket.local_address, socket.ipv6) != local.address) ||
            (address_text(socket.remote_address, socket.ipv6) != remote.address)) {
            continue;
        }
        target.socket = socket;
        target.local = local;
        target.remote = remote;
        target.owners.clear();
        for (const ProcessSockets& process : snapshot.processes) {
            if (std::binary_search(process.inodes.begin(), process.inodes.end(), socket.inode) &&
                (socket.inode != 0U)) {
                target.owners.push_back(Owner{process.pid, process.name});
            }
        }
        return true;
    }
    return false;
}

std::string close_refusal(const CloseTarget& target, const std::vector<std::int32_t>& ancestors) {
    if (target.socket.listening) {
        return std::string{
            tr("it is a port a program waits on, not a connection: closing it would stop that server "
               "(stop the program instead)")};
    }
    if (target.socket.state == static_cast<std::uint8_t>(platform::SocketState::kTimeWait)) {
        return std::string{tr("it is already closing (time-wait): no program holds it, and the kernel ends it soon")};
    }
    for (const Owner& owner : target.owners) {
        if (std::find(ancestors.begin(), ancestors.end(), owner.pid) != ancestors.end()) {
            return fill(tr("it is the connection this program runs over ({0}, pid {1}): closing it would cut you "
                           "off"),
                        {owner.name, std::to_string(owner.pid)});
        }
    }
    return {};
}

std::vector<std::int32_t> ancestor_pids(const platform::SystemRoots& roots, const std::int32_t self_pid) {
    std::vector<std::int32_t> pids{};
    std::int32_t pid{self_pid};
    for (std::size_t step{0U}; (step < kMaxAncestors) && (pid >= kInit); ++step) {
        pids.push_back(pid);
        if (pid == kInit) {
            break;
        }
        const Expected<platform::ProcessStat> stat{platform::read_process_stat(roots, pid)};
        if (!stat.has_value()) {
            break;
        }
        pid = stat.value().ppid;
    }
    return pids;
}

std::string target_text(const CloseTarget& target) {
    const std::string ends{endpoint_text(target.local) + " -> " + endpoint_text(target.remote)};
    if (target.owners.empty()) {
        return fill(tr("the connection {0} (its program could not be seen)"), {ends});
    }
    return fill(tr("the connection {0} of {1}"), {ends, owners_text(target.owners)});
}

std::string close_connection(const CloseTarget& target, const SocketDestroyer& destroy, takt::Status& status) {
    status = destroy(target.socket);
    const std::string what{target_text(target)};
    if (status == takt::Status::kOk) {
        return fill(tr("Closed {0}. The program gets an error on its next use of it and may connect again at once; to "
                       "keep it away, stop the program or block the address in the firewall."),
                    {what});
    }
    if (status == takt::Status::kNotFound) {
        return fill(tr("Not closed: {0} ended, or another took its addresses, since it was looked up."), {what});
    }
    if (status == takt::Status::kPermissionDenied) {
        return fill(tr("Not closed: only root may close a connection ({0})."), {what});
    }
    if (status == takt::Status::kNotSupported) {
        return fill(tr("Not closed: this kernel cannot close connections (it needs Linux 4.5 with "
                       "CONFIG_INET_DIAG_DESTROY) ({0})."),
                    {what});
    }
    return fill(tr("Not closed: {0} ({1})."), {what, takt::to_string(status)});
}

}  // namespace house::network
