#include <fcntl.h>
#include <pwd.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <string>
#include <vector>

#include "platform/environment.hpp"
#include "platform/expected.hpp"
#include "platform/spawn.hpp"
#include "takt/time/clock.hpp"
#include "test_framework.hpp"

namespace {

using house::platform::SpawnOptions;
using house::platform::SpawnResult;
using std::chrono::milliseconds;

[[nodiscard]] std::string shell() {
    const house::Expected<std::string> found{house::platform::find_program("sh")};
    return found.has_value() ? found.value() : std::string{"/bin/sh"};
}

[[nodiscard]] SpawnOptions script(const std::string& text) {
    SpawnOptions options{};
    options.arguments = {shell(), "-c", text};
    options.environment = house::platform::sanitized_environment(house::platform::Variables{}, {});
    return options;
}

[[nodiscard]] SpawnResult run(const SpawnOptions& options) {
    SpawnResult result{};
    CHECK(house::platform::run_program(options, result) == takt::Status::kOk);
    return result;
}

[[nodiscard]] std::int64_t elapsed_ms(const takt::MonotonicClock::time_point start) {
    return std::chrono::duration_cast<milliseconds>(takt::MonotonicClock::now() - start).count();
}

/// Ignores SIGPIPE while alive, as the command line and the window do (spawn.hpp's precondition).
class IgnoreSigpipe final {
public:
    IgnoreSigpipe() noexcept : previous_{std::signal(SIGPIPE, SIG_IGN)} {}
    IgnoreSigpipe(const IgnoreSigpipe&) = delete;
    IgnoreSigpipe& operator=(const IgnoreSigpipe&) = delete;
    IgnoreSigpipe(IgnoreSigpipe&&) = delete;
    IgnoreSigpipe& operator=(IgnoreSigpipe&&) = delete;
    ~IgnoreSigpipe() {
        static_cast<void>(std::signal(SIGPIPE, previous_));
    }

private:
    void (*previous_)(int);
};

}  // namespace

TEST_CASE(find_program_searches_only_absolute_folders) {
    const house::Expected<std::string> sh{house::platform::find_program("sh")};
    REQUIRE(sh.has_value());
    CHECK(sh.value().front() == '/');
    CHECK(house::platform::find_program("sh", ":relative:/bin").value() == "/bin/sh");
    CHECK(house::platform::find_program("sh", "relative:.").status() == takt::Status::kNotFound);
    CHECK(house::platform::find_program("no-such-program-x").status() == takt::Status::kNotFound);
    CHECK(house::platform::find_program("bin/sh").status() == takt::Status::kInvalidArgument);
    CHECK(house::platform::find_program("/bin/sh").value() == "/bin/sh");
}

TEST_CASE(sanitized_environment_keeps_only_what_is_asked) {
    const house::platform::Variables from{{"HOME", "/home/ana"}, {"PATH", "/evil"}, {"LD_PRELOAD", "x.so"}};
    const house::platform::Variables clean{house::platform::sanitized_environment(from, {"HOME", "MISSING"})};
    CHECK(clean.size() == 3U);
    CHECK(clean.at("HOME") == "/home/ana");
    CHECK(clean.at("PATH") == std::string{house::platform::kSafePath});
    CHECK(clean.at("LC_ALL") == "C");
}

TEST_CASE(run_collects_output_errors_and_exit_code) {
    const SpawnResult result{run(script("echo out; echo err >&2; exit 3"))};
    CHECK(result.exit_code == 3);
    CHECK(result.signal == 0);
    CHECK(result.output == "out\n");
    CHECK(result.errors == "err\n");
    CHECK(!result.succeeded());
    CHECK(run(script("true")).succeeded());
}

TEST_CASE(run_feeds_input_and_gives_the_environment_and_root_folder) {
    SpawnOptions cat{script("cat")};
    cat.input = std::string(200000U, 'z');  // larger than a pipe's buffer
    const SpawnResult echoed{run(cat)};
    CHECK(echoed.output.size() == 200000U);
    SpawnOptions env{script("echo \"$LC_ALL $PATH $HOME\"; pwd")};
    env.environment = house::platform::sanitized_environment({{"HOME", "/h"}}, {"HOME"});
    CHECK(run(env).output == ("C " + std::string{house::platform::kSafePath} + " /h\n/\n"));
}

TEST_CASE(run_survives_a_program_that_ignores_its_input) {
    const IgnoreSigpipe ignore{};
    SpawnOptions options{script("exit 0")};
    options.input = std::string(1000000U, 'z');
    CHECK(run(options).exit_code == 0);
}

TEST_CASE(run_ends_a_program_at_its_timeout) {
    SpawnOptions options{script("sleep 10")};
    options.timeout = milliseconds{200};
    const auto start{takt::MonotonicClock::now()};
    const SpawnResult result{run(options)};
    CHECK(result.timed_out);
    CHECK(result.signal == SIGTERM);
    CHECK(elapsed_ms(start) < 5000);
}

TEST_CASE(run_kills_a_program_that_ignores_sigterm) {
    SpawnOptions options{script("trap '' TERM; sleep 10")};
    options.timeout = milliseconds{200};
    options.grace = milliseconds{200};
    const auto start{takt::MonotonicClock::now()};
    const SpawnResult result{run(options)};
    CHECK(result.timed_out);
    CHECK(result.signal == SIGKILL);
    CHECK(elapsed_ms(start) < 5000);
}

TEST_CASE(run_ends_the_whole_process_group) {
    // The shell starts a background sleep that keeps stdout open: ending only the shell would leave it running and
    // the output open for 30 seconds.
    SpawnOptions options{script("sleep 30 & sleep 30")};
    options.timeout = milliseconds{200};
    const auto start{takt::MonotonicClock::now()};
    static_cast<void>(run(options));
    CHECK(elapsed_ms(start) < 5000);
}

TEST_CASE(run_honours_cancel_unless_uninterruptible) {
    const std::atomic<bool> cancel{true};
    SpawnOptions options{script("sleep 10")};
    options.cancel = &cancel;
    const SpawnResult cancelled{run(options)};
    CHECK(cancelled.cancelled);
    CHECK(!cancelled.timed_out);
    SpawnOptions steady{script("sleep 0.3; echo done")};
    steady.cancel = &cancel;
    steady.interruptible = false;
    const SpawnResult finished{run(steady)};
    CHECK(!finished.cancelled);
    CHECK(finished.output == "done\n");
}

TEST_CASE(run_cuts_output_at_its_limit) {
    SpawnOptions options{script("i=0; while [ $i -lt 2000 ]; do echo 0123456789; i=$((i+1)); done")};
    options.max_output = 1000U;
    const SpawnResult result{run(options)};
    CHECK(result.truncated);
    CHECK(result.output.size() == 1000U);
    CHECK(result.exit_code == 0);
}

TEST_CASE(run_leaks_no_descriptors_into_the_program) {
    const int leaked{::open("/dev/null", O_RDONLY)};  // deliberately without O_CLOEXEC
    REQUIRE(leaked > STDERR_FILENO);
    // "; true" keeps the shell alive (BusyBox's sh would exec ls in its place, and ls would list its own descriptor
    // of the folder it reads): the shell's descriptors are listed, and they must be 0, 1 and 2 only.
    const SpawnResult result{run(script("ls /proc/$$/fd; true"))};
    static_cast<void>(::close(leaked));
    CHECK(result.output == "0\n1\n2\n");
}

TEST_CASE(run_reports_programs_that_cannot_start) {
    SpawnOptions missing{};
    missing.arguments = {"/no/such/program"};
    SpawnResult result{};
    CHECK(house::platform::run_program(missing, result) == takt::Status::kNotFound);
    SpawnOptions relative{};
    relative.arguments = {"sh", "-c", "true"};
    CHECK(house::platform::run_program(relative, result) == takt::Status::kInvalidArgument);
    CHECK(house::platform::run_program(SpawnOptions{}, result) == takt::Status::kInvalidArgument);
}

TEST_CASE(run_as_needs_root_and_refuses_root_itself) {
    house::platform::Credentials someone{};
    someone.uid = 65534U;
    someone.gid = 65534U;
    SpawnOptions options{script("id -u")};
    options.run_as = &someone;
    SpawnResult result{};
    if (::geteuid() != 0U) {
        CHECK(house::platform::run_program(options, result) == takt::Status::kPermissionDenied);
    }
    const house::platform::Credentials root{};
    options.run_as = &root;
    CHECK(house::platform::run_program(options, result) == takt::Status::kInvalidArgument);
}

TEST_CASE(run_as_drops_to_the_account_for_good) {
    if (::geteuid() != 0U) {
        return;  // needs root: runs in CI's root step and the container job, never as root on a workstation
    }
    house::platform::Credentials nobody{};
    nobody.uid = 65534U;
    nobody.gid = 65534U;
    SpawnOptions options{
        script("id -u; id -g; id -G; grep NoNewPrivs /proc/self/status; "
               "su -c true root </dev/null >/dev/null 2>&1 && echo regained || echo kept")};
    options.run_as = &nobody;
    const SpawnResult result{run(options)};
    CHECK(result.output == "65534\n65534\n65534\nNoNewPrivs:\t1\nkept\n");
}

TEST_CASE(credentials_of_this_account_include_its_primary_group) {
    const passwd* const account{::getpwuid(::getuid())};  // NOLINT(concurrency-mt-unsafe): tests run on one thread
    REQUIRE(account != nullptr);
    const house::Expected<house::platform::Credentials> credentials{
        house::platform::credentials_of(account->pw_name, account->pw_uid, account->pw_gid)};
    REQUIRE(credentials.has_value());
    CHECK(credentials.value().uid == ::getuid());
    bool primary{false};
    for (const std::uint32_t group : credentials.value().groups) {
        primary = primary || (group == account->pw_gid);
    }
    CHECK(primary);
}

TEST_CASE(self_executable_is_this_test_program) {
    const house::Expected<std::string> self{house::platform::self_executable()};
    REQUIRE(self.has_value());
    const std::string suffix{"/house_platform_tests"};
    CHECK(self.value().size() > suffix.size());
    CHECK(self.value().substr(self.value().size() - suffix.size()) == suffix);
}
