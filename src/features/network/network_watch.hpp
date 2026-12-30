/// @file network_watch.hpp
/// @brief Live monitoring of the network (docs/FEATURES.md, 9, item 11): one sample per interval, made from the report
///        of two snapshots, and the recent history of the totals for sparklines. Plain data, so `network --watch`,
///        the window's graph and the tests share it.

#ifndef HOUSE_FEATURES_NETWORK_NETWORK_WATCH_HPP
#define HOUSE_FEATURES_NETWORK_NETWORK_WATCH_HPP

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "features/network/network.hpp"

namespace house::network {

/// Samples kept for the sparklines (two minutes at one a second).
inline constexpr std::size_t kWatchHistory{120U};

/// What the network did over one interval.
struct WatchSample final {
    std::int64_t wall_seconds{0};  ///< core::wall_now() when it was taken
    double seconds{0.0};           ///< the interval measured
    /// Every interface but the loopback, which only carries this machine's talk to itself.
    std::uint64_t received_per_second{0};
    std::uint64_t sent_per_second{0};
    std::size_t connections{0};  ///< to or from other machines (not loopback)
    std::size_t inbound{0};      ///< of those, made to this machine's ports
    std::size_t listening{0};    ///< ports in use
    std::size_t hidden_sockets{0};
    std::vector<InterfaceUsage> interfaces;  ///< as in the report: busiest first
    std::vector<ProcessUsage> processes;     ///< the busiest, at most the top asked for
};

/// @return whether @p name is the loopback interface ("lo").
[[nodiscard]] bool is_loopback_interface(std::string_view name) noexcept;

/// The sample of @p report (made from two snapshots), taken at @p wall_seconds, with its @p top busiest processes.
[[nodiscard]] WatchSample watch_sample(const Report& report, std::int64_t wall_seconds, std::size_t top);

/// The totals of the last kWatchHistory samples (or fewer), oldest first.
class WatchHistory final {
public:
    void add(const WatchSample& sample);
    [[nodiscard]] const std::vector<std::uint64_t>& received() const noexcept {
        return received_;
    }
    [[nodiscard]] const std::vector<std::uint64_t>& sent() const noexcept {
        return sent_;
    }
    [[nodiscard]] std::uint64_t peak_received() const noexcept;
    [[nodiscard]] std::uint64_t peak_sent() const noexcept;

private:
    std::vector<std::uint64_t> received_;
    std::vector<std::uint64_t> sent_;
};

}  // namespace house::network

#endif  // HOUSE_FEATURES_NETWORK_NETWORK_WATCH_HPP
