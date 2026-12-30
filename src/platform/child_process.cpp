#include "platform/child_process.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <csignal>
#include <thread>
#include <vector>

#include "platform/output.hpp"
#include "takt/time/clock.hpp"

namespace house::platform {

namespace {

constexpr std::array<int, 7U> kResetSignals{SIGPIPE, SIGINT, SIGTERM, SIGQUIT, SIGHUP, SIGCHLD, SIGTSTP};
/// Descriptors closed in the child, at most: past this a program has no business keeping any open.
constexpr int kMaxDescriptors{65536};
constexpr std::size_t kChunk{65536U};
constexpr std::chrono::milliseconds kReapStep{20};

[[nodiscard]] int close_limit() noexcept {
    struct rlimit limit{};
    int result{1024};
    if ((::getrlimit(RLIMIT_NOFILE, &limit) == 0) && (limit.rlim_cur != RLIM_INFINITY)) {
        result = (limit.rlim_cur < static_cast<rlim_t>(kMaxDescriptors)) ? static_cast<int>(limit.rlim_cur)
                                                                         : kMaxDescriptors;
    }
    return result;
}

/// In the child, between fork and exec: only async-signal-safe calls.
[[noreturn]] void become(const int input, const int output, const char* const program, char* const* const arguments,
                         char* const* const environment, const int limit) noexcept {
    static_cast<void>(::setpgid(0, 0));  // fails only for a process that leads a group already
    for (const int number : kResetSignals) {
        struct sigaction action{};
        action.sa_handler = SIG_DFL;  // NOLINT(cppcoreguidelines-pro-type-union-access): sigaction's own layout
        static_cast<void>(::sigaction(number, &action, nullptr));  // cannot fail: these signals can be reset
    }
    sigset_t none{};
    static_cast<void>(::sigemptyset(&none));  // cannot fail
    // The child is single-threaded after fork, so the process-wide mask is its own.
    static_cast<void>(::sigprocmask(SIG_SETMASK, &none, nullptr));  // NOLINT(concurrency-mt-unsafe): see above
    const bool ok{(::dup2(input, STDIN_FILENO) >= 0) && (::dup2(output, STDOUT_FILENO) >= 0)};
    for (int fd{STDERR_FILENO + 1}; ok && (fd < limit); ++fd) {
        static_cast<void>(::close(fd));  // nothing is lost when closing fails
    }
    if (ok && (::chdir("/") == 0)) {
        static_cast<void>(::execve(program, arguments, environment));  // returns only when it has failed
    }
    ::_exit(127);
}

}  // namespace

ChildProcess::~ChildProcess() {
    terminate();
}

takt::Status ChildProcess::start(const std::vector<std::string>& arguments, const Variables& environment) {
    if (pid_ > 0) {
        return takt::Status::kAlreadyRunning;
    }
    if (arguments.empty() || arguments.front().empty() || (arguments.front().front() != '/')) {
        return takt::Status::kInvalidArgument;
    }
    std::vector<char*> argv{};
    argv.reserve(arguments.size() + 1U);
    for (const std::string& argument : arguments) {
        // execve does not change its arguments; it takes them as char* for historical reasons.
        argv.push_back(
            const_cast<char*>(argument.c_str()));  // NOLINT(cppcoreguidelines-pro-type-const-cast): see above
    }
    argv.push_back(nullptr);
    std::vector<std::string> entries{};
    entries.reserve(environment.size());
    for (const auto& variable : environment) {
        entries.push_back(variable.first + "=" + variable.second);
    }
    std::vector<char*> envp{};
    envp.reserve(entries.size() + 1U);
    for (std::string& entry : entries) {
        envp.push_back(entry.data());
    }
    envp.push_back(nullptr);

    std::array<int, 2U> to_child{-1, -1};
    std::array<int, 2U> from_child{-1, -1};
    if (::pipe2(to_child.data(), O_CLOEXEC) != 0) {
        return takt::Status::kSystemError;
    }
    if (::pipe2(from_child.data(), O_CLOEXEC) != 0) {
        static_cast<void>(::close(to_child[0]));  // an end of a pipe: closing cannot lose data
        static_cast<void>(::close(to_child[1]));  // an end of a pipe: closing cannot lose data
        return takt::Status::kSystemError;
    }
    const int limit{close_limit()};
    const pid_t child{::fork()};
    if (child == 0) {
        become(to_child[0], from_child[1], argv.front(), argv.data(), envp.data(), limit);
    }
    static_cast<void>(::close(to_child[0]));    // an end of a pipe: closing cannot lose data
    static_cast<void>(::close(from_child[1]));  // an end of a pipe: closing cannot lose data
    if (child < 0) {
        static_cast<void>(::close(to_child[1]));    // an end of a pipe: closing cannot lose data
        static_cast<void>(::close(from_child[0]));  // an end of a pipe: closing cannot lose data
        return takt::Status::kSystemError;
    }
    pid_ = child;
    input_ = to_child[1];
    output_ = from_child[0];
    buffer_.clear();
    ended_ = false;
    return takt::Status::kOk;
}

takt::Status ChildProcess::write_line(const std::string_view line) {
    if (input_ < 0) {
        return takt::Status::kDisconnected;
    }
    std::string text{line};
    text += '\n';
    // The caller ignores SIGPIPE (see spawn.hpp), so a program that closed its stdin gives EPIPE here.
    const takt::Status status{write_all(input_, text)};
    return (status == takt::Status::kOk) ? status : takt::Status::kDisconnected;
}

bool ChildProcess::take_line(std::string& line) {
    const std::size_t end{buffer_.find('\n')};
    const bool found{end != std::string::npos};
    if (found) {
        line = buffer_.substr(0U, end);
        buffer_.erase(0U, end + 1U);
    }
    return found;
}

takt::Status ChildProcess::read_line(const std::chrono::milliseconds timeout, std::string& line) {
    if (take_line(line)) {
        return takt::Status::kOk;
    }
    if (ended_ || (output_ < 0)) {
        return takt::Status::kDisconnected;
    }
    const takt::TimePoint deadline{takt::MonotonicClock::now() + timeout};
    takt::Status status{takt::Status::kTimeout};
    // Each pass waits for data until the deadline, reads what came, and stops at a whole line.
    while (status == takt::Status::kTimeout) {
        const auto left{std::chrono::duration_cast<std::chrono::milliseconds>(deadline - takt::MonotonicClock::now())};
        if (left.count() < 0) {
            break;
        }
        pollfd watch{output_, POLLIN, 0};
        const int ready{::poll(&watch, 1U, static_cast<int>(left.count()))};
        if (ready == 0) {
            break;
        }
        if ((ready < 0) && (errno != EINTR)) {
            status = takt::Status::kSystemError;
            break;
        }
        std::vector<char> chunk(kChunk);
        const ssize_t count{::read(output_, chunk.data(), chunk.size())};
        if (count == 0) {
            ended_ = true;
            status = takt::Status::kDisconnected;
        } else if (count > 0) {
            buffer_.append(chunk.data(), static_cast<std::size_t>(count));
            if (take_line(line)) {
                status = takt::Status::kOk;
            } else if (buffer_.size() > kMaxLine) {
                status = takt::Status::kResourceLimit;
            } else {
                // Part of a line: wait for the rest.
            }
        } else if (errno != EINTR) {
            status = takt::Status::kSystemError;
        } else {
            // Interrupted: wait again.
        }
    }
    return status;
}

bool ChildProcess::reap(const int options) noexcept {
    int wait_status{0};
    const pid_t done{::waitpid(pid_, &wait_status, options)};
    return (done == pid_) || ((done < 0) && (errno == ECHILD));
}

void ChildProcess::terminate(const std::chrono::milliseconds grace) noexcept {
    if (input_ >= 0) {
        static_cast<void>(::close(input_));  // an end of a pipe: closing cannot lose data
        input_ = -1;
    }
    if (pid_ > 0) {
        bool gone{false};
        const takt::TimePoint deadline{takt::MonotonicClock::now() + grace};
        while (!gone && (takt::MonotonicClock::now() < deadline)) {
            gone = reap(WNOHANG);
            if (!gone) {
                std::this_thread::sleep_for(kReapStep);
            }
        }
        if (!gone) {
            static_cast<void>(::kill(-pid_, SIGTERM));  // the group may have ended already
            const takt::TimePoint second{takt::MonotonicClock::now() + grace};
            while (!gone && (takt::MonotonicClock::now() < second)) {
                gone = reap(WNOHANG);
                if (!gone) {
                    std::this_thread::sleep_for(kReapStep);
                }
            }
        }
        if (!gone) {
            static_cast<void>(::kill(-pid_, SIGKILL));  // the group may have ended already
            static_cast<void>(reap(0));                 // it was killed: this only collects it
        }
        pid_ = -1;
    }
    if (output_ >= 0) {
        static_cast<void>(::close(output_));  // an end of a pipe: closing cannot lose data
        output_ = -1;
    }
}

}  // namespace house::platform
