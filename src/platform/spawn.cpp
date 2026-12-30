#include "platform/spawn.hpp"

#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <utility>
#include <vector>

#include "platform/paths.hpp"
#include "takt/time/clock.hpp"
#include "takt/time/deadline.hpp"

namespace house::platform {

namespace {

using std::chrono::milliseconds;

constexpr std::size_t kReadChunk{65536U};
/// Descriptors the child closes before exec, besides its three: the first this many (bounded, see close_inherited).
constexpr int kMaxDescriptorsToClose{65536};
/// After the program exits, how long output still held open by something it started is read.
constexpr milliseconds kDrainTime{1000};
/// A poll never waits longer, so a cancel is seen within this time.
constexpr milliseconds kPollSlice{100};
/// Bounds the event loop on top of its deadline.
constexpr std::uint64_t kMaxLoopPasses{100000000U};
constexpr std::array<int, 8U> kResetSignals{{SIGPIPE, SIGINT, SIGTERM, SIGQUIT, SIGHUP, SIGCHLD, SIGUSR1, SIGUSR2}};

/// A pipe whose ends close when it goes out of scope (unless taken).
class Pipe final {
public:
    Pipe() noexcept : ok_{::pipe2(ends_.data(), O_CLOEXEC) == 0} {}
    Pipe(const Pipe&) = delete;
    Pipe& operator=(const Pipe&) = delete;
    Pipe(Pipe&&) = delete;
    Pipe& operator=(Pipe&&) = delete;
    ~Pipe() {
        close_read();
        close_write();
    }
    [[nodiscard]] bool ok() const noexcept {
        return ok_;
    }
    [[nodiscard]] int read_end() const noexcept {
        return ends_[0U];
    }
    [[nodiscard]] int write_end() const noexcept {
        return ends_[1U];
    }
    void close_read() noexcept {
        close_end(0U);
    }
    void close_write() noexcept {
        close_end(1U);
    }

private:
    void close_end(const std::size_t index) noexcept {
        if (ends_[index] >= 0) {
            static_cast<void>(::close(ends_[index]));  // an end of a pipe: closing cannot lose data
            ends_[index] = -1;
        }
    }
    std::array<int, 2U> ends_{{-1, -1}};
    bool ok_;
};

/// The child's part of SpawnOptions::run_as, prepared before fork.
struct ChildCredentials final {
    bool drop{false};
    uid_t uid{0U};
    gid_t gid{0U};
    const gid_t* groups{nullptr};
    std::size_t group_count{0U};
};

/// Takes the credentials and proves they cannot be undone. Runs in the child: system calls only.
/// @return 0, or the errno to report.
[[nodiscard]] int drop_privileges(const ChildCredentials& credentials) noexcept {
    int failure{0};
    if ((::setgroups(credentials.group_count, credentials.groups) != 0) ||
        (::setresgid(credentials.gid, credentials.gid, credentials.gid) != 0) ||
        (::setresuid(credentials.uid, credentials.uid, credentials.uid) != 0)) {
        failure = errno;
    } else if ((::setresuid(0U, 0U, 0U) == 0) || (::geteuid() != credentials.uid) || (::getegid() != credentials.gid)) {
        failure = EPERM;  // root could be regained, or the ids are not what was asked: never run like that
    } else if (::prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL) != 0) {
        failure = errno;  // no set-uid program may give the rights back
    } else {
        // Dropped for good.
    }
    return failure;
}

/// Runs in the child between fork and exec: only async-signal-safe calls, nothing that allocates.
[[noreturn]] void exec_child(const Pipe& input, const Pipe& output, const Pipe& errors, const Pipe& report,
                             const char* const program, char* const* const arguments, char* const* const environment,
                             const int close_limit, const ChildCredentials& credentials) noexcept {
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
    bool ok{(::dup2(input.read_end(), STDIN_FILENO) >= 0) && (::dup2(output.write_end(), STDOUT_FILENO) >= 0) &&
            (::dup2(errors.write_end(), STDERR_FILENO) >= 0)};
    // Descriptors a library opened without O_CLOEXEC must not leak into the program (close_range needs Linux 5.9).
    for (int fd{STDERR_FILENO + 1}; ok && (fd < close_limit); ++fd) {
        if (fd != report.write_end()) {
            static_cast<void>(::close(fd));  // nothing is lost when closing fails
        }
    }
    int number{0};
    if (ok && credentials.drop) {
        number = drop_privileges(credentials);
        ok = (number == 0);
    }
    ok = ok && (::chdir("/") == 0);
    if (ok) {
        static_cast<void>(::execve(program, arguments, environment));  // returns only when it has failed
    }
    if (number == 0) {
        number = errno;
    }
    // Nothing else can be done if this fails: the parent then sees the pipe close and waits for exit code 127.
    const ssize_t reported{::write(report.write_end(), &number, sizeof(number))};
    static_cast<void>(reported);  // nobody is left to tell
    ::_exit(127);
}

void set_non_blocking(const int fd) noexcept {
    const int flags{::fcntl(fd, F_GETFL)};
    if (flags >= 0) {
        static_cast<void>(::fcntl(fd, F_SETFL, flags | O_NONBLOCK));  // NOLINT(hicpp-signed-bitwise): fcntl flags
    }
}

/// Reads what is available from @p fd into @p text (up to @p limit, the rest dropped). @return false at end of file.
[[nodiscard]] bool drain(const int fd, std::string& text, const std::size_t limit, bool& truncated) {
    std::vector<char> buffer(kReadChunk);
    const ssize_t count{::read(fd, buffer.data(), buffer.size())};
    if (count > 0) {
        const std::size_t size{static_cast<std::size_t>(count)};
        const std::size_t room{(text.size() < limit) ? (limit - text.size()) : 0U};
        text.append(buffer.data(), std::min(size, room));
        truncated = truncated || (size > room);
        return true;
    }
    return (count < 0) && ((errno == EAGAIN) || (errno == EINTR));
}

[[nodiscard]] int descriptor_limit() noexcept {
    struct rlimit limit{};
    int result{1024};
    if ((::getrlimit(RLIMIT_NOFILE, &limit) == 0) && (limit.rlim_cur != RLIM_INFINITY)) {
        result = static_cast<int>(std::min<rlim_t>(limit.rlim_cur, static_cast<rlim_t>(kMaxDescriptorsToClose)));
    }
    return result;
}

/// The parent's side: feeds the input, collects the output, waits, and ends the group on a timeout or cancel.
class Supervisor final {
public:
    Supervisor(const SpawnOptions& options, SpawnResult& result, const pid_t pid) noexcept
        : options_{&options}, result_{&result}, pid_{pid}, deadline_{takt::Deadline::after(options.timeout)} {}

    void run(Pipe& input, Pipe& output, Pipe& errors) {
        set_non_blocking(input.write_end());
        set_non_blocking(output.read_end());
        set_non_blocking(errors.read_end());
        if (options_->input.empty()) {
            input.close_write();
        }
        takt::Deadline drain_until{takt::Deadline::never()};
        for (std::uint64_t pass{0U}; pass < kMaxLoopPasses; ++pass) {
            reap();
            const bool open_pipes{(output.read_end() >= 0) || (errors.read_end() >= 0)};
            if (exited_ && (!open_pipes || drain_until.expired())) {
                break;
            }
            if (exited_ && drain_until.is_never()) {
                drain_until = takt::Deadline::after(kDrainTime);  // something it started still holds the output
            }
            if (!exited_) {
                check_limits();
            }
            poll_once(input, output, errors);
        }
        if (!exited_) {
            end_group(SIGKILL);
            wait_blocking();
        }
    }

private:
    void poll_once(Pipe& input, Pipe& output, Pipe& errors) {
        std::array<pollfd, 3U> fds{
            {{output.read_end(), POLLIN, 0}, {errors.read_end(), POLLIN, 0}, {input.write_end(), POLLOUT, 0}}};
        const int wait{static_cast<int>(
            std::min(kPollSlice, std::chrono::duration_cast<milliseconds>(deadline_.remaining())).count())};
        if (::poll(fds.data(), fds.size(), std::max(wait, 1)) <= 0) {
            return;  // timeout or EINTR: the loop checks the limits again
        }
        if ((fds[0U].revents != 0) &&
            !drain(output.read_end(), result_->output, options_->max_output, result_->truncated)) {
            output.close_read();
        }
        if ((fds[1U].revents != 0) &&
            !drain(errors.read_end(), result_->errors, options_->max_output, result_->truncated)) {
            errors.close_read();
        }
        if (fds[2U].revents != 0) {
            write_input(input);
        }
    }

    void write_input(Pipe& input) noexcept {
        const std::string& text{options_->input};
        const ssize_t count{::write(input.write_end(), text.data() + written_, text.size() - written_)};
        if (count > 0) {
            written_ += static_cast<std::size_t>(count);
        }
        // Done, or the program closed its stdin (EPIPE, SIGPIPE being ignored): it gets no more.
        if ((written_ >= text.size()) || ((count < 0) && (errno != EAGAIN) && (errno != EINTR))) {
            input.close_write();
        }
    }

    void check_limits() noexcept {
        const bool cancel{options_->interruptible && (options_->cancel != nullptr) &&
                          options_->cancel->load(std::memory_order_relaxed)};
        if (!terminating_ && (cancel || deadline_.expired())) {
            result_->cancelled = cancel;
            result_->timed_out = !cancel;
            terminating_ = true;
            end_group(SIGTERM);
            kill_at_ = takt::Deadline::after(options_->grace);
        } else if (terminating_ && kill_at_.expired()) {
            end_group(SIGKILL);
            kill_at_ = takt::Deadline::never();
        } else {
            // Running within its limits.
        }
    }

    void end_group(const int number) const noexcept {
        static_cast<void>(::kill(-pid_, number));  // the group may have ended already
    }

    void reap() noexcept {
        if (exited_) {
            return;
        }
        int status{0};
        const pid_t done{::waitpid(pid_, &status, WNOHANG)};
        if (done == pid_) {
            record(status);
        }
    }

    void wait_blocking() noexcept {
        int status{0};
        pid_t done{-1};
        // EINTR is the only reason to repeat; the bound only guards against a signal storm.
        for (std::uint32_t attempt{0U}; (attempt < 1000U) && (done != pid_); ++attempt) {
            done = ::waitpid(pid_, &status, 0);
            if ((done < 0) && (errno != EINTR)) {
                break;
            }
        }
        if (done == pid_) {
            record(status);
        }
    }

    void record(const int status) noexcept {
        exited_ = true;
        if (WIFEXITED(status)) {                       // NOLINT(hicpp-signed-bitwise): POSIX macro
            result_->exit_code = WEXITSTATUS(status);  // NOLINT(hicpp-signed-bitwise): POSIX macro
        } else if (WIFSIGNALED(status)) {              // NOLINT(hicpp-signed-bitwise): POSIX macro
            result_->signal = WTERMSIG(status);        // NOLINT(hicpp-signed-bitwise): POSIX macro
        } else {
            // Stopped or continued: waitpid without WUNTRACED does not report those.
        }
    }

    const SpawnOptions* options_;
    SpawnResult* result_;
    pid_t pid_;
    takt::Deadline deadline_;
    takt::Deadline kill_at_{takt::Deadline::never()};
    std::size_t written_{0U};
    bool exited_{false};
    bool terminating_{false};
};

[[nodiscard]] bool is_executable_file(const std::string& path) noexcept {
    struct stat info{};
    return (::stat(path.c_str(), &info) == 0) && S_ISREG(info.st_mode) && (::access(path.c_str(), X_OK) == 0);
}

}  // namespace

Expected<Credentials> credentials_of(const std::string& user, const std::uint32_t uid, const std::uint32_t gid) {
    // getgrouplist says how many groups there are when the buffer is too small; the bound covers Linux's 65536.
    constexpr int kMaxGroups{65536};
    int count{64};
    std::vector<gid_t> groups(static_cast<std::size_t>(count));
    bool done{false};
    for (std::uint32_t attempt{0U}; (attempt < 4U) && !done; ++attempt) {
        int wanted{count};
        // Not thread-safe through NSS: the caller runs it from one thread (spawn.hpp).
        if (::getgrouplist(user.c_str(), gid, groups.data(), &wanted) >= 0) {  // NOLINT(concurrency-mt-unsafe): above
            groups.resize(static_cast<std::size_t>(wanted));
            done = true;
        } else if ((wanted > count) && (wanted <= kMaxGroups)) {
            count = wanted;
            groups.resize(static_cast<std::size_t>(count));
        } else {
            break;
        }
    }
    if (!done) {
        return Expected<Credentials>::failure(takt::Status::kNotFound);
    }
    Credentials credentials{};
    credentials.uid = uid;
    credentials.gid = gid;
    credentials.groups.assign(groups.begin(), groups.end());
    return Expected<Credentials>::success(std::move(credentials));
}

Expected<std::string> self_executable() {
    std::vector<char> buffer(4096U);
    const ssize_t length{::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1U)};
    if (length <= 0) {
        return Expected<std::string>::failure(takt::Status::kNotFound);
    }
    return Expected<std::string>::success(std::string{buffer.data(), static_cast<std::size_t>(length)});
}

Variables sanitized_environment(const Variables& from, const std::vector<std::string>& keep) {
    Variables environment{};
    for (const std::string& name : keep) {
        const auto found{from.find(name)};
        if (found != from.end()) {
            environment[name] = found->second;
        }
    }
    environment["PATH"] = std::string{kSafePath};
    environment["LC_ALL"] = "C";
    return environment;
}

Expected<std::string> find_program(const std::string_view name, const std::string_view search_path) {
    if (name.find('/') != std::string_view::npos) {
        const Expected<std::string> normalized{normalize_path(name)};
        if (!normalized.has_value()) {
            return Expected<std::string>::failure(takt::Status::kInvalidArgument);
        }
        return is_executable_file(normalized.value()) ? Expected<std::string>::success(normalized.value())
                                                      : Expected<std::string>::failure(takt::Status::kNotFound);
    }
    std::size_t index{0U};
    // Each pass consumes one folder of the search path.
    while (index <= search_path.size()) {
        const std::size_t end{std::min(search_path.find(':', index), search_path.size())};
        const std::string_view folder{search_path.substr(index, end - index)};
        index = end + 1U;
        if (folder.empty() || (folder.front() != '/')) {
            continue;  // an empty or relative entry would mean the current folder: never
        }
        std::string candidate{join_path(folder, name)};
        if (is_executable_file(candidate)) {
            return Expected<std::string>::success(std::move(candidate));
        }
    }
    return Expected<std::string>::failure(takt::Status::kNotFound);
}

takt::Status run_program(const SpawnOptions& options, SpawnResult& result) {
    result = SpawnResult{};
    if (options.arguments.empty() || options.arguments.front().empty() || (options.arguments.front().front() != '/') ||
        ((options.run_as != nullptr) && (options.run_as->uid == 0U))) {
        return takt::Status::kInvalidArgument;
    }
    if ((options.run_as != nullptr) && (::geteuid() != 0U)) {
        return takt::Status::kPermissionDenied;
    }
    std::vector<gid_t> groups{};
    ChildCredentials credentials{};
    if (options.run_as != nullptr) {
        groups.assign(options.run_as->groups.begin(), options.run_as->groups.end());
        credentials.drop = true;
        credentials.uid = options.run_as->uid;
        credentials.gid = options.run_as->gid;
        credentials.groups = groups.data();
        credentials.group_count = groups.size();
    }
    // Everything the child needs is prepared before fork: the child must not allocate.
    std::vector<char*> arguments{};
    arguments.reserve(options.arguments.size() + 1U);
    std::vector<std::string> argument_copies{options.arguments};
    for (std::string& argument : argument_copies) {
        arguments.push_back(argument.data());
    }
    arguments.push_back(nullptr);
    std::vector<std::string> pairs{};
    pairs.reserve(options.environment.size());
    for (const auto& entry : options.environment) {
        pairs.push_back(entry.first + "=" + entry.second);
    }
    std::vector<char*> environment{};
    environment.reserve(pairs.size() + 1U);
    for (std::string& pair : pairs) {
        environment.push_back(pair.data());
    }
    environment.push_back(nullptr);
    const int close_limit{descriptor_limit()};

    Pipe input{};
    Pipe output{};
    Pipe errors{};
    Pipe report{};
    if (!input.ok() || !output.ok() || !errors.ok() || !report.ok()) {
        return takt::Status::kSystemError;
    }
    const pid_t pid{::fork()};
    if (pid < 0) {
        return takt::Status::kSystemError;
    }
    if (pid == 0) {
        exec_child(input, output, errors, report, arguments.front(), arguments.data(), environment.data(), close_limit,
                   credentials);
    }
    // Also set here: the program must be in its own group before the parent may signal the group.
    static_cast<void>(::setpgid(pid, pid));
    input.close_read();
    output.close_write();
    errors.close_write();
    report.close_write();

    // The report pipe closes on a successful exec (O_CLOEXEC) or carries the errno of a failed one.
    int exec_error{0};
    ssize_t got{-1};
    for (std::uint32_t attempt{0U}; (attempt < 1000U) && (got < 0); ++attempt) {
        got = ::read(report.read_end(), &exec_error, sizeof(exec_error));
        if ((got < 0) && (errno != EINTR)) {
            break;
        }
    }
    if (got == static_cast<ssize_t>(sizeof(exec_error))) {
        int wait_status{0};
        static_cast<void>(::waitpid(pid, &wait_status, 0));  // only collects the child, whose error is known
        takt::Status status{takt::Status::kSystemError};
        if (exec_error == EPERM) {
            status = takt::Status::kPermissionDenied;  // the credentials could not be taken
        } else if ((exec_error == ENOENT) || (exec_error == EACCES) || (exec_error == ENOEXEC)) {
            status = takt::Status::kNotFound;
        } else {
            // Anything else stays a system error.
        }
        return status;
    }
    Supervisor supervisor{options, result, pid};
    supervisor.run(input, output, errors);
    return takt::Status::kOk;
}

}  // namespace house::platform
