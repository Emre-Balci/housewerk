/// @file restart.hpp
/// @brief What needs a restart after upgrades (docs/FEATURES.md, 9, item 5): programs that still run code from
///        files an upgrade removed or replaced (their /proc/<pid>/maps name them "(deleted)"), grouped by the systemd
///        unit or session they run in, with the command that restarts each; and whether the machine needs a reboot
///        (a newer kernel installed, the running kernel's modules removed, or the distribution's flag).
///
/// It only reads. A command is text for the person to run; Housewerk never runs it. Unit names come from cgroup
/// paths, which a user can name in a delegated subtree, so a name that is not a valid unit name gets no command.
/// Without root, other users' processes cannot be read (their count is reported). Only system calls of Linux 3.10.

#ifndef HOUSE_FEATURES_RESTART_RESTART_HPP
#define HOUSE_FEATURES_RESTART_RESTART_HPP

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "platform/proc.hpp"
#include "platform/system_roots.hpp"

namespace house::restart {

/// Files listed per restart: enough to see why, short enough to read.
inline constexpr std::size_t kMaxFilesShown{16U};

/// What runs the old code, in the order a report lists them.
enum class Kind : std::uint8_t {
    kSystemManager,  ///< systemd itself (PID 1, init.scope)
    kSystemService,  ///< a system service: `systemctl restart <unit>`
    kUserManager,    ///< a user's systemd (user@<uid>.service)
    kUserService,    ///< a user service: `systemctl --user restart <unit>`, as that user
    kSession,        ///< a login session (session-<n>.scope): log out and back in
    kContainer,      ///< a container (docker-, libpod-, crio-, cri-containerd- scopes): restart the container
    kProgram,        ///< anything else: restart the program
};

/// Where systemd placed a process, from its cgroup path.
struct Place final {
    Kind kind{Kind::kProgram};
    std::string unit;     ///< the unit ("nginx.service", "docker-1a2b.scope"); empty for a program outside units
    std::string session;  ///< for kSession: its number
};

/// @return the place of a process in @p cgroup_path ("/system.slice/nginx.service"); a path that is empty, not
///         systemd's, or with a unit whose name is not valid is a kProgram without unit.
[[nodiscard]] Place place_of(std::string_view cgroup_path);

/// @return whether @p name is a valid systemd unit name (letters, digits and `:-_.\@`, a known suffix, at most 255).
[[nodiscard]] bool is_unit_name(std::string_view name) noexcept;

/// @return whether @p file is code of the system: executable, or a shared library (".so"), under /usr, /lib*,
///         /bin, /sbin or /opt. Data files (caches, locales), shared memory and memfd are left out.
[[nodiscard]] bool is_system_code(const platform::DeletedMapping& file);

/// What was read of one process that runs deleted code.
struct ProcessFacts final {
    std::int32_t pid{0};
    std::uint32_t uid{0};
    std::string name;
    std::string cgroup;              ///< systemd's cgroup path; empty when unknown
    std::vector<std::string> files;  ///< the deleted system code it runs
};

/// One thing to restart.
struct Restart final {
    Kind kind{Kind::kProgram};
    std::string unit;
    std::string session;
    std::uint32_t uid{0};  ///< for user kinds, sessions and programs: whose
    std::string user;      ///< that account's name ("1000" when it has none)
    std::vector<std::int32_t> pids;
    std::vector<std::string> names;  ///< the programs' names, each once
    std::vector<std::string> files;  ///< at most kMaxFilesShown
    std::size_t more_files{0};       ///< files beyond those
    /// The command that restarts it; empty for a session, a container or a program (the text says what to do).
    std::string command;
    /// Restarting it can end sessions, the desktop or the network connection: a reboot may be gentler.
    bool caution{false};
};

/// @return the restarts of @p processes, one per unit (and user, for user units), session or program, in Kind order
///         and then by unit or name. @p users maps uids to account names.
[[nodiscard]] std::vector<Restart> group_restarts(const std::vector<ProcessFacts>& processes,
                                                  const std::map<std::uint32_t, std::string>& users);

/// @return below 0, 0 or above 0 as @p a is older than, the same as or newer than @p b: runs of digits compare as
///         numbers, the rest as text ("6.8.0-49-generic" is newer than "6.8.0-9-generic").
[[nodiscard]] int compare_versions(std::string_view a, std::string_view b) noexcept;

/// @return a kernel release's flavour: the last '-' part when it holds a letter and no '.' ("generic", "amd64");
///         empty otherwise ("4.18.0-553.el8_10.x86_64"). Only kernels of the running flavour are compared.
[[nodiscard]] std::string kernel_flavour(std::string_view release);

/// Whether the machine needs a reboot.
struct RebootCheck final {
    /// Empty, or the container the system runs in ("docker", "podman", "lxc", "wsl"...): its host's kernel runs,
    /// so kernels are not compared.
    std::string container;
    bool kernel_checked{false};           ///< the installed kernels were found and compared
    std::string running;                  ///< the running kernel's release
    std::string newest;                   ///< the newest installed of the same flavour (empty when none)
    bool newer_kernel{false};             ///< newest is newer than running
    bool running_removed{false};          ///< the running kernel's modules folder is gone (an upgrade removed it)
    bool flagged{false};                  ///< the distribution says so (/run/reboot-required)
    std::vector<std::string> flagged_by;  ///< the packages it names (/run/reboot-required.pkgs)

    [[nodiscard]] bool needed() const noexcept {
        return newer_kernel || running_removed || flagged;
    }
};

/// @return the decision for @p running against @p installed (the module folders' names); @p container as in
///         RebootCheck.
[[nodiscard]] RebootCheck decide_reboot(std::string running, const std::vector<std::string>& installed,
                                        std::string container, bool flagged, std::vector<std::string> flagged_by);

/// The whole check.
struct Report final {
    bool root{false};
    RebootCheck reboot;
    std::vector<Restart> restarts;
    std::size_t processes{0};   ///< processes read
    std::size_t unreadable{0};  ///< other users' processes that could not be read (without root)

    [[nodiscard]] bool anything() const noexcept {
        return reboot.needed() || !restarts.empty();
    }
};

/// Counts of a report by what the person does.
struct Counts final {
    std::size_t services{0};       ///< system services and systemd
    std::size_t user_services{0};  ///< user services and user managers
    std::size_t sessions{0};
    std::size_t programs{0};  ///< programs and containers
};
[[nodiscard]] Counts count(const Report& report) noexcept;

/// Reads every process under @p roots (skipping @p self_pid), the kernels and the reboot flag.
/// @p root: whether this process may read every process.
[[nodiscard]] Report check(const platform::SystemRoots& roots, bool root, std::int32_t self_pid);

}  // namespace house::restart

#endif  // HOUSE_FEATURES_RESTART_RESTART_HPP
