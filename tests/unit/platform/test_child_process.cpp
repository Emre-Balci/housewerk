// A program kept running with a line conversation: /bin/sh scripts stand in for the engine's server.

#include <chrono>
#include <csignal>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "platform/child_process.hpp"
#include "takt/time/clock.hpp"
#include "test_framework.hpp"

using house::platform::ChildProcess;

namespace {

constexpr std::chrono::milliseconds kWait{5000};
/// Writes tried after a program ended, 10 ms apart: far longer than the kernel takes to release its stdin.
constexpr std::uint32_t kWriteAttempts{500U};

/// Ignores SIGPIPE while alive, as the programs do from start-up (platform::ignore_broken_pipes).
class IgnoreSigpipe final {
public:
    IgnoreSigpipe() noexcept : previous_{std::signal(SIGPIPE, SIG_IGN)} {}
    ~IgnoreSigpipe() {
        static_cast<void>(std::signal(SIGPIPE, previous_));
    }
    IgnoreSigpipe(const IgnoreSigpipe&) = delete;
    IgnoreSigpipe& operator=(const IgnoreSigpipe&) = delete;
    IgnoreSigpipe(IgnoreSigpipe&&) = delete;
    IgnoreSigpipe& operator=(IgnoreSigpipe&&) = delete;

private:
    void (*previous_)(int);
};

[[nodiscard]] std::vector<std::string> shell(const std::string& script) {
    return {"/bin/sh", "-c", script};
}

}  // namespace

TEST_CASE(child_process_talks_in_lines) {
    const IgnoreSigpipe ignore{};
    ChildProcess child{};
    REQUIRE(child.start(shell("echo hello; while read -r line; do echo \"got $line\"; done"), {}) == takt::Status::kOk);
    CHECK(child.running());
    CHECK(child.start(shell("true"), {}) == takt::Status::kAlreadyRunning);
    std::string line{};
    REQUIRE(child.read_line(kWait, line) == takt::Status::kOk);
    CHECK(line == "hello");
    REQUIRE(child.write_line("one") == takt::Status::kOk);
    REQUIRE(child.write_line("two") == takt::Status::kOk);
    REQUIRE(child.read_line(kWait, line) == takt::Status::kOk);
    CHECK(line == "got one");
    REQUIRE(child.read_line(kWait, line) == takt::Status::kOk);
    CHECK(line == "got two");
    // Nothing more to say: a short wait times out.
    CHECK(child.read_line(std::chrono::milliseconds{50}, line) == takt::Status::kTimeout);
    child.terminate();
    CHECK(!child.running());
    CHECK(child.write_line("three") == takt::Status::kDisconnected);
}

TEST_CASE(child_process_reports_the_end_of_its_output) {
    const IgnoreSigpipe ignore{};
    ChildProcess child{};
    REQUIRE(child.start(shell("printf 'last\\npartial'"), {}) == takt::Status::kOk);
    std::string line{};
    REQUIRE(child.read_line(kWait, line) == takt::Status::kOk);
    CHECK(line == "last");
    // A line without its newline is not a line; then the output ends.
    CHECK(child.read_line(kWait, line) == takt::Status::kDisconnected);
    CHECK(child.read_line(kWait, line) == takt::Status::kDisconnected);
    // The program ended: writing to it fails without killing this process (SIGPIPE ignored, as in the programs). The
    // kernel may release the program's stdin a moment after its stdout (both are closed in one deferred batch at its
    // exit), and until then a write only fills the pipe: so the writes are tried for a while, and one must fail.
    takt::Status written{takt::Status::kOk};
    for (std::uint32_t attempt{0U}; (attempt < kWriteAttempts) && (written == takt::Status::kOk); ++attempt) {
        written = child.write_line("anyone?");
        if (written == takt::Status::kOk) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
    }
    CHECK(written == takt::Status::kDisconnected);
}

TEST_CASE(child_process_gets_exactly_the_environment_given) {
    ChildProcess child{};
    REQUIRE(child.start(shell("echo \"[$ONLY][$HOME]\""), {{"ONLY", "this"}}) == takt::Status::kOk);
    std::string line{};
    REQUIRE(child.read_line(kWait, line) == takt::Status::kOk);
    CHECK(line == "[this][]");
}

TEST_CASE(child_process_refuses_relative_programs) {
    ChildProcess child{};
    CHECK(child.start({"sh", "-c", "true"}, {}) == takt::Status::kInvalidArgument);
    CHECK(child.start({}, {}) == takt::Status::kInvalidArgument);
    CHECK(!child.running());
}

TEST_CASE(child_process_ends_a_program_that_ignores_its_input_closing) {
    ChildProcess child{};
    // Ignores SIGTERM too: only SIGKILL ends it.
    REQUIRE(child.start(shell("trap '' TERM; echo up; while true; do sleep 1; done"), {}) == takt::Status::kOk);
    std::string line{};
    REQUIRE(child.read_line(kWait, line) == takt::Status::kOk);
    const takt::TimePoint start{takt::MonotonicClock::now()};
    child.terminate(std::chrono::milliseconds{100});
    CHECK(!child.running());
    CHECK((takt::MonotonicClock::now() - start) < std::chrono::seconds{3});
}
