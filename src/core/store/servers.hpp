/// @file servers.hpp
/// @brief The servers Housewerk connects to, and the list of the recent ones (`servers.txt` in the user's config
///        folder), shared by the window (Engine > Connect to a server...) and `housewerk tui` (Connect to a server).
///
/// A destination is given to ssh after `--`, and only fixed words follow it, so it is checked to be a host name and
/// nothing else. The list is one line per server, newest first: `ssh <destination>` or `sudo <destination>`.

#ifndef HOUSE_CORE_STORE_SERVERS_HPP
#define HOUSE_CORE_STORE_SERVERS_HPP

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "takt/core/status.hpp"

namespace house::core {

/// Where ssh is looked for.
inline constexpr const char* kSshProgram{"/usr/bin/ssh"};
/// The most servers the list keeps, newest first.
inline constexpr std::size_t kMaxRecentHosts{8U};
/// The longest destination accepted.
inline constexpr std::size_t kMaxDestination{255U};
/// The list's file name in the config folder.
inline constexpr std::string_view kServersFileName{"servers.txt"};

/// A server Housewerk may drive.
struct RemoteHost final {
    /// What is given to ssh: `host`, `user@host`, an alias of ~/.ssh/config or `ssh://user@host:port`.
    std::string destination;
    /// Runs Housewerk through sudo there (as root), not as the account ssh signs in to.
    bool administrator{false};

    [[nodiscard]] bool operator==(const RemoteHost& other) const {
        return (destination == other.destination) && (administrator == other.administrator);
    }
    [[nodiscard]] bool operator!=(const RemoteHost& other) const {
        return !(*this == other);
    }
};

/// @return empty when @p destination can be given to ssh, else a sentence saying what is wrong. Refused: an empty or
///         over-long one, one starting with '-' (ssh would read it as an option), and any character besides letters,
///         digits and `.-_@:/[]%` (spaces, quotes and shell characters have no place in a host name).
[[nodiscard]] std::string destination_problem(std::string_view destination);

/// Puts @p host first in @p recent (removing an earlier copy) and keeps at most kMaxRecentHosts.
void remember_host(std::vector<RemoteHost>& recent, RemoteHost host);

/// @return the hosts of the list file's @p text, in order: one per line, `ssh <destination>` or `sudo <destination>`.
///         Empty lines, `#` comments and lines that are not usable are skipped; at most kMaxRecentHosts are taken.
[[nodiscard]] std::vector<RemoteHost> parse_hosts(std::string_view text);

/// @return the list file's text for @p hosts.
[[nodiscard]] std::string format_hosts(const std::vector<RemoteHost>& hosts);

/// Reads the list file @p path into @p hosts (a regular file, at most 64 KiB, never through a link).
/// @return kOk (a missing file gives an empty list), or the error of read_small_file().
[[nodiscard]] takt::Status read_hosts(std::string_view path, std::vector<RemoteHost>& hosts);

/// Writes @p hosts to @p path atomically with mode 0600. @return the error of write_file_atomically().
[[nodiscard]] takt::Status write_hosts(std::string_view path, const std::vector<RemoteHost>& hosts);

}  // namespace house::core

#endif  // HOUSE_CORE_STORE_SERVERS_HPP
