#include "platform/interactive.hpp"

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <csignal>

namespace house::platform {

namespace {

constexpr std::array<int, 8U> kResetSignals{{SIGPIPE, SIGINT, SIGTERM, SIGQUIT, SIGHUP, SIGCHLD, SIGUSR1, SIGUSR2}};
/// A wait interrupted by a signal is retried this many times at most (a person's Ctrl+C reaches us too).
constexpr int kMaxWaitRetries{1000000};
/// The exit status of the child when exec failed: the shell's "command not found".
constexpr int kExecFailed{127};

}  // namespace

Expected<int> run_interactive(const std::vector<std::string>& arguments) {
    if (arguments.empty() || arguments.front().empty() || (arguments.front().front() != '/')) {
        return Expected<int>::failure(takt::Status::kInvalidArgument);
    }
    std::vector<char*> argv{};
    argv.reserve(arguments.size() + 1U);
    for (const std::string& argument : arguments) {
        // execv does not change its arguments; it takes them as char* for historical reasons.
        argv.push_back(
            const_cast<char*>(argument.c_str()));  // NOLINT(cppcoreguidelines-pro-type-const-cast): see above
    }
    argv.push_back(nullptr);
    if (::access(arguments.front().c_str(), X_OK) != 0) {
        return Expected<int>::failure(takt::Status::kNotFound);
    }

    const pid_t child{::fork()};
    if (child < 0) {
        return Expected<int>::failure(takt::Status::kSystemError);
    }
    if (child == 0) {
        // Only system calls from here to exec (this process has threads).
        for (const int signal_number : kResetSignals) {
            static_cast<void>(::signal(signal_number, SIG_DFL));  // cannot fail: these signals can be reset
        }
        ::execv(argv.front(), argv.data());
        ::_exit(kExecFailed);
    }

    int wait_status{0};
    pid_t waited{-1};
    for (int attempt{0}; attempt < kMaxWaitRetries; ++attempt) {
        waited = ::waitpid(child, &wait_status, 0);
        if ((waited >= 0) || (errno != EINTR)) {
            break;
        }
    }
    if (waited != child) {
        return Expected<int>::failure(takt::Status::kSystemError);
    }
    int code{1};
    if (WIFEXITED(wait_status)) {
        code = WEXITSTATUS(wait_status);
    } else if (WIFSIGNALED(wait_status)) {
        code = 128 + WTERMSIG(wait_status);
    } else {
        // Stopped or continued: not reported without WUNTRACED; keep the failure.
    }
    return Expected<int>::success(code);
}

Expected<std::uint32_t> file_owner(const std::string& path) {
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0) {
        return Expected<std::uint32_t>::failure((errno == ENOENT) ? takt::Status::kNotFound
                                                                  : takt::Status::kSystemError);
    }
    if (!S_ISREG(info.st_mode)) {
        return Expected<std::uint32_t>::failure(takt::Status::kInvalidArgument);
    }
    return Expected<std::uint32_t>::success(std::uint32_t{info.st_uid});
}

}  // namespace house::platform
