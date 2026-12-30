#include "features/network/network_watch.hpp"

#include <algorithm>

namespace house::network {

namespace {

void push_bounded(std::vector<std::uint64_t>& values, const std::uint64_t value) {
    if (values.size() >= kWatchHistory) {
        values.erase(values.begin());
    }
    values.push_back(value);
}

[[nodiscard]] std::uint64_t peak(const std::vector<std::uint64_t>& values) noexcept {
    return values.empty() ? 0U : *std::max_element(values.begin(), values.end());
}

}  // namespace

bool is_loopback_interface(const std::string_view name) noexcept {
    return name == "lo";
}

WatchSample watch_sample(const Report& report, const std::int64_t wall_seconds, const std::size_t top) {
    WatchSample sample{};
    sample.wall_seconds = wall_seconds;
    sample.seconds = report.seconds;
    sample.hidden_sockets = report.hidden_sockets;
    sample.listening = report.ports.size();
    for (const InterfaceUsage& interface : report.interfaces) {
        if (!is_loopback_interface(interface.name) && interface.has_rates) {
            sample.received_per_second += interface.received_per_second;
            sample.sent_per_second += interface.sent_per_second;
        }
    }
    for (const Connection& connection : report.connections) {
        if (!connection.loopback) {
            ++sample.connections;
            sample.inbound += connection.inbound ? 1U : 0U;
        }
    }
    sample.interfaces = report.interfaces;
    const std::size_t shown{std::min(report.processes.size(), top)};
    sample.processes.assign(report.processes.begin(), report.processes.begin() + static_cast<std::ptrdiff_t>(shown));
    return sample;
}

void WatchHistory::add(const WatchSample& sample) {
    push_bounded(received_, sample.received_per_second);
    push_bounded(sent_, sample.sent_per_second);
}

std::uint64_t WatchHistory::peak_received() const noexcept {
    return peak(received_);
}

std::uint64_t WatchHistory::peak_sent() const noexcept {
    return peak(sent_);
}

}  // namespace house::network
