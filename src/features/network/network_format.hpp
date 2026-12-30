/// @file network_format.hpp
/// @brief The network report as text and as JSON, for `housewerk network`, and the words the panel and the TUI share.

#ifndef HOUSE_FEATURES_NETWORK_NETWORK_FORMAT_HPP
#define HOUSE_FEATURES_NETWORK_NETWORK_FORMAT_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "features/network/network.hpp"
#include "features/network/network_watch.hpp"

namespace house::network {

/// Rows per list by default, and the most a list may show.
inline constexpr std::size_t kDefaultTop{20U};
inline constexpr std::size_t kMaxTop{100000U};

/// Which parts of the report to show; none set means all of them.
struct Sections final {
    bool usage{false};        ///< interfaces and the processes that use the network
    bool ports{false};        ///< ports in use and their programs
    bool connections{false};  ///< every connection and its program
    bool who{false};          ///< machines connected to this one, and who is logged in

    [[nodiscard]] bool any() const noexcept {
        return usage || ports || connections || who;
    }
    /// @return these sections, or all of them when none is set.
    [[nodiscard]] Sections or_all() const noexcept {
        return any() ? *this : Sections{true, true, true, true};
    }
};

/// "tcp" or "udp".
[[nodiscard]] std::string protocol_name(platform::SocketProtocol protocol);
/// "established", "listen", "time-wait"...
[[nodiscard]] std::string state_name(std::uint8_t state);
/// "192.0.2.7:443", "[2001:db8::1]:443", "*:22".
[[nodiscard]] std::string endpoint_text(const Endpoint& endpoint);
/// "sshd (pid 812)", "nginx (pids 10, 11, 12)"; "-" when no process could be seen.
[[nodiscard]] std::string owners_text(const std::vector<Owner>& owners);
/// "1.5 MiB/s".
[[nodiscard]] std::string rate_text(std::uint64_t bytes_per_second);
/// "3 min", "2 h 5 min", "4 days".
[[nodiscard]] std::string duration_text(std::int64_t seconds);

/// What the report could not see, as sentences: other users' processes without root, a table the kernel did not
/// give, no login records.
[[nodiscard]] std::vector<std::string> report_notes(const Report& report);

/// @param top rows per list. @param now Unix time, for how long ago each person logged in.
[[nodiscard]] std::string render_text(const Report& report, const Sections& sections, std::size_t top,
                                      std::int64_t now);
[[nodiscard]] std::string render_json(const Report& report, const Sections& sections, std::size_t top);

/// The live screen of `network --watch` on a terminal: the totals with their sparklines and peaks, the connections,
/// each interface and the busiest programs. @p interval: seconds between samples. @p width: the terminal's columns
/// (0: unknown); lines are cut to it so a redraw never wraps.
[[nodiscard]] std::string render_watch_screen(const WatchSample& sample, const WatchHistory& history,
                                              std::uint32_t interval, std::uint32_t width);
/// One line per sample, for a pipe or a log: time, totals, connections, the busiest program.
[[nodiscard]] std::string render_watch_line(const WatchSample& sample);
/// One sample as one line of JSON (JSON Lines).
[[nodiscard]] std::string render_watch_json(const WatchSample& sample);

}  // namespace house::network

#endif  // HOUSE_FEATURES_NETWORK_NETWORK_FORMAT_HPP
