/// @file spawn.hpp
/// @brief Running another program (apt, journalctl, docker, conda...) and collecting its output.
///
/// The program runs:
/// - in a process group of its own, so a terminal's Ctrl+C reaches Housewerk, which decides about cancelling, and a
///   timeout or a cancel ends the program and everything it started (SIGTERM, then SIGKILL after a grace period);
/// - with the environment the caller gives (sanitized_environment() by default: LC_ALL=C so that output parses the
///   same on every system, and a fixed PATH: never the caller's PATH, which a user controls when Housewerk runs as
///   root);
/// - from "/", with default signal handling and no inherited descriptors besides its stdin, stdout and stderr;
/// - with its output cut at a limit (and flagged), so a runaway program cannot exhaust memory.
/// - optionally with another account's credentials (SpawnOptions::run_as, as root only): this is how Housewerk works on
///   a user's files with that user's rights. The child takes the user's groups, gid and uid before exec, checks that it
///   cannot become root again, and sets PR_SET_NO_NEW_PRIVS so that no set-uid program can give rights back. Only
///   system calls run between fork and exec (no allocation, no locks), so this is safe in a multi-threaded program;
///   the work itself is done by the program exec'd (Housewerk's own worker, see self_executable()).
/// The parent must ignore SIGPIPE (the command line and the window do at start-up, with ignore_broken_pipes()): a
/// program that closes its stdin early must not kill Housewerk while it writes the input. Uses only system calls of
/// Linux 3.10.

#ifndef HOUSE_PLATFORM_SPAWN_HPP
#define HOUSE_PLATFORM_SPAWN_HPP

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/environment.hpp"
#include "platform/expected.hpp"
#include "takt/core/status.hpp"

static_assert(std::atomic<bool>::is_always_lock_free);

namespace house::platform {

/// The search path for programs: system folders only.
inline constexpr std::string_view kSafePath{"/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"};

/// @return an environment for child programs: PATH=kSafePath and LC_ALL=C, plus the variables of @p keep that are
///         set in @p from (for example HOME, or DOCKER_HOST).
[[nodiscard]] Variables sanitized_environment(const Variables& from, const std::vector<std::string>& keep);

/// @return the absolute path of the executable @p name found in @p search_path (colon-separated); @p name itself when
///         it is already an absolute path to an executable. kNotFound otherwise; kInvalidArgument for a name with a
///         slash that is not absolute.
[[nodiscard]] Expected<std::string> find_program(std::string_view name, std::string_view search_path = kSafePath);

/// An account to run a program as: its uid, its primary gid and its supplementary groups.
struct Credentials final {
    std::uint32_t uid{0U};
    std::uint32_t gid{0U};
    std::vector<std::uint32_t> groups;
};

/// @return the credentials of the account @p user (uid @p uid, primary group @p gid), with its supplementary groups
///         from the group database (getgrouplist: NSS sources count). kNotFound when the groups cannot be read.
/// @pre no other thread uses the group database meanwhile: call it during start-up or from one thread.
[[nodiscard]] Expected<Credentials> credentials_of(const std::string& user, std::uint32_t uid, std::uint32_t gid);

/// @return the absolute path of this program's executable (/proc/self/exe), to start Housewerk's own worker.
[[nodiscard]] Expected<std::string> self_executable();

struct SpawnOptions final {
    std::vector<std::string> arguments;  ///< arguments[0] is the program: an absolute path (see find_program)
    Variables environment;               ///< the child's whole environment
    std::string input;                   ///< written to its stdin, which is then closed
    std::chrono::milliseconds timeout{std::chrono::minutes{10}};  ///< then the program is ended
    std::chrono::milliseconds grace{std::chrono::seconds{2}};     ///< between SIGTERM and SIGKILL
    std::size_t max_output{std::size_t{8U} * 1024U * 1024U};      ///< per stream; more is read and dropped
    const std::atomic<bool>* cancel{nullptr};
    /// false for steps that must not be cut short (removing packages): a cancel is then ignored; the timeout still
    /// applies, so give such a step a long one.
    bool interruptible{true};
    /// Run the program as this account (nullptr: as this process). Needs this process to be root.
    const Credentials* run_as{nullptr};
};

struct SpawnResult final {
    int exit_code{-1};   ///< the program's exit status; -1 when it did not exit normally
    int signal{0};       ///< the signal that ended it, 0 when it exited
    std::string output;  ///< stdout
    std::string errors;  ///< stderr
    bool truncated{false};
    bool timed_out{false};
    bool cancelled{false};

    [[nodiscard]] bool succeeded() const noexcept {
        return (exit_code == 0) && !timed_out && !cancelled;
    }
};

/// Runs the program and waits for it. @return kOk when it ran (its exit status is in @p result, which may be a
/// failure); kInvalidArgument for no arguments, a relative program path or run_as with uid 0; kPermissionDenied for
/// run_as without root, or when the credentials could not be taken; kNotFound when it cannot be executed;
/// kSystemError when pipes or the process cannot be created.
[[nodiscard]] takt::Status run_program(const SpawnOptions& options, SpawnResult& result);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_SPAWN_HPP
