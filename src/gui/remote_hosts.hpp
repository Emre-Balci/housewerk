/// @file remote_hosts.hpp
/// @brief The window's engine on another machine (docs/ARCHITECTURE.md, 4.6 and 9): `ssh <destination> housewerk serve
///        --stdio`, optionally through `sudo -n` there, and the list of servers the window connected to lately.
///
/// The window has no terminal, so ssh runs with BatchMode: it signs in only with a key or an ssh-agent, to a host
/// already in known_hosts, and sudo only works where it asks no password for housewerk. Anything else fails with a
/// sentence that says how to set it up. The list is kept in the window's user's config folder, read and written on a
/// thread of its own: the window's thread never touches a file.

#ifndef HOUSE_GUI_REMOTE_HOSTS_HPP
#define HOUSE_GUI_REMOTE_HOSTS_HPP

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "core/store/servers.hpp"
#include "gui/process_backend.hpp"

namespace house::gui {

// The host, its check and the list are shared with `housewerk tui` (core/store/servers.hpp).
using core::destination_problem;
using core::format_hosts;
using core::kMaxDestination;
using core::kMaxRecentHosts;
using core::kSshProgram;
using core::parse_hosts;
using core::remember_host;
using core::RemoteHost;

/// @return the name of @p host's engine in the window: "server1 via ssh" or "server1 via ssh and sudo".
[[nodiscard]] std::string remote_label(const RemoteHost& host);

/// @return the command that runs `housewerk serve --stdio` on @p host through @p ssh_program: no terminal, BatchMode, a
///         connection time limit and keep-alives, no forwardings; with what ssh needs of this process's environment
///         (home, user, the agent's socket, Kerberos). @p host must have no destination_problem().
[[nodiscard]] ProcessCommand ssh_command(const RemoteHost& host, const std::string& ssh_program = kSshProgram);

/// What the list file's worker reports.
struct HostsEvent final {
    bool loaded{false};             ///< true: `hosts` is the file as read (empty when there is none)
    std::vector<RemoteHost> hosts;  ///< when loaded
    std::string error;              ///< a read or a write failed: why (the list then lives only in this window)
};

/// The list file, read once when made and written after each change, on a thread of its own.
class RecentHostsFile final {
public:
    /// Finds the file's path on the worker thread. @return false with a sentence in @p error.
    using Locate = std::function<bool(std::string& path, std::string& error)>;

    /// Starts the worker, which locates and reads the file and reports one `loaded` event (or an error).
    explicit RecentHostsFile(Locate locate);
    /// Finishes a write that was asked for, then stops.
    ~RecentHostsFile();
    RecentHostsFile(const RecentHostsFile&) = delete;
    RecentHostsFile& operator=(const RecentHostsFile&) = delete;
    RecentHostsFile(RecentHostsFile&&) = delete;
    RecentHostsFile& operator=(RecentHostsFile&&) = delete;

    /// Writes @p hosts (atomically, mode 0600). Writes asked for before the worker gets to them are merged: the last
    /// one is written.
    void save(std::vector<RemoteHost> hosts);
    /// @return the events since the last call; never waits.
    [[nodiscard]] std::vector<HostsEvent> poll();

private:
    void work();
    void emit(HostsEvent event);

    Locate locate_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool save_pending_{false};
    std::vector<RemoteHost> to_save_;
    std::vector<HostsEvent> events_;
    bool stopping_{false};
    std::thread worker_;
};

/// Locates the list in the config folder of the user running this process (`$XDG_CONFIG_HOME/housewerk/servers.txt`).
[[nodiscard]] bool locate_user_hosts_file(std::string& path, std::string& error);

}  // namespace house::gui

#endif  // HOUSE_GUI_REMOTE_HOSTS_HPP
