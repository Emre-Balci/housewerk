/// @file fleet.hpp
/// @brief Several servers at a glance (docs/FEATURES.md, 9, item 8): `housewerk summary --json` run on each over ssh,
///        several at once, and the answers added up.
///
/// It only reads, there and here. ssh signs in with keys or the agent only (BatchMode), to servers already in
/// known_hosts, so nothing waits on a password; with `sudo`, the server runs `sudo -n housewerk`, which fails at once
/// when sudo would ask. The remote command is fixed words: nothing typed reaches the remote shell, and a destination
/// is checked (core::destination_problem) before it is used.

#ifndef HOUSE_FEATURES_FLEET_FLEET_HPP
#define HOUSE_FEATURES_FLEET_FLEET_HPP

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/summary.hpp"
#include "platform/environment.hpp"
#include "platform/spawn.hpp"

namespace house::fleet {

inline constexpr std::size_t kMaxHosts{1000U};
inline constexpr std::size_t kDefaultParallel{8U};
inline constexpr std::size_t kMaxParallel{64U};
/// A server that has not answered after this long is given up (the scan there is ended with the connection).
inline constexpr std::uint32_t kDefaultTimeoutSeconds{600U};
inline constexpr std::uint32_t kMaxTimeoutSeconds{24U * 3600U};
/// The longest hosts file read.
inline constexpr std::size_t kMaxHostsFileBytes{std::size_t{1U} << 20U};
/// The longest problem kept for a server (the last line of ssh's or Housewerk's error output).
inline constexpr std::size_t kMaxProblem{300U};

/// Adds the destinations in @p text (a hosts file: one per line, `#` starts a comment, blank lines skipped, the
/// first word of a line only) to @p hosts, each once; lines that are not a valid destination go to @p problems.
void parse_hosts(std::string_view text, std::vector<std::string>& hosts, std::vector<std::string>& problems);

/// Adds the destinations of @p list (separated by commas or spaces) to @p hosts, as parse_hosts() does.
void parse_host_list(std::string_view list, std::vector<std::string>& hosts, std::vector<std::string>& problems);

/// @return the arguments that run `housewerk summary --json` on @p destination: `ssh -T -o BatchMode=yes -o
///         ConnectTimeout=20 ... -- destination [sudo -n] housewerk summary --json`.
[[nodiscard]] std::vector<std::string> ssh_arguments(std::string_view destination, bool sudo,
                                                     std::string_view ssh_program);

/// @return the environment ssh gets: HOME, USER, LOGNAME, PATH, LANG, SSH_AUTH_SOCK, XDG_RUNTIME_DIR and KRB5CCNAME
///         of @p from (the agent and the person's ssh configuration must reach it).
[[nodiscard]] platform::Variables ssh_environment(const platform::Variables& from);

/// What one server answered.
struct HostResult final {
    std::string destination;
    bool answered{false};
    std::string problem;  ///< when not answered: why, for the person
    core::MachineSummary summary;
};

/// @return the result for @p destination from how ssh ended (@p ran: run_program()'s status; @p result).
[[nodiscard]] HostResult interpret(std::string_view destination, bool sudo, takt::Status ran,
                                   const platform::SpawnResult& result);

struct FleetOptions final {
    std::vector<std::string> hosts;
    bool sudo{false};
    std::size_t parallel{kDefaultParallel};
    std::chrono::seconds timeout{kDefaultTimeoutSeconds};
    std::string ssh_program;  ///< absolute; empty: core::kSshProgram
    platform::Variables environment;
    const std::atomic<bool>* cancel{nullptr};
};

/// Runs the summary on every host of @p options, at most `parallel` at once, and waits for all.
/// @return one result per host, in the order of @p options.hosts.
[[nodiscard]] std::vector<HostResult> run_fleet(const FleetOptions& options);

/// The answers added up.
struct Totals final {
    std::size_t answered{0U};
    std::size_t failed{0U};
    std::uint64_t bytes{0U};
    std::uint64_t items{0U};
    std::map<std::string, std::uint64_t> groups;  ///< bytes by group
    std::size_t need_restart{0U};                 ///< servers where something needs a restart
    std::size_t need_reboot{0U};
    std::size_t incomplete{0U};  ///< servers whose scan was stopped
};
[[nodiscard]] Totals add_up(const std::vector<HostResult>& results);

/// The file system of @p summary with the least free space, by share.
struct LowestSpace final {
    std::string mount;          ///< empty when the summary lists none
    std::uint64_t percent{0U};  ///< available of total, in whole percent
    std::uint64_t available{0U};
};
[[nodiscard]] LowestSpace lowest_space(const core::MachineSummary& summary);

}  // namespace house::fleet

#endif  // HOUSE_FEATURES_FLEET_FLEET_HPP
