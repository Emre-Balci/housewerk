#include <unistd.h>

#include <array>
#include <csignal>
#include <cstddef>
#include <string>
#include <string_view>

#include "platform/output.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

/// A pipe closed on destruction, so a failed REQUIRE does not leak descriptors.
class Pipe {
public:
    Pipe() noexcept : ok_{::pipe(fds_.data()) == 0} {}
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
    [[nodiscard]] int read_fd() const noexcept {
        return fds_[0];
    }
    [[nodiscard]] int write_fd() const noexcept {
        return fds_[1];
    }
    void close_read() noexcept {
        if (fds_[0] >= 0) {
            static_cast<void>(::close(fds_[0]));
            fds_[0] = -1;
        }
    }
    void close_write() noexcept {
        if (fds_[1] >= 0) {
            static_cast<void>(::close(fds_[1]));
            fds_[1] = -1;
        }
    }

private:
    std::array<int, 2> fds_{{-1, -1}};
    bool ok_;
};

/// Ignores SIGPIPE while alive: writing to a closed pipe must return an error, not kill the test program.
class IgnoreSigpipe {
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

TEST_CASE(write_all_writes_everything_to_a_pipe) {
    const Pipe pipe;
    REQUIRE(pipe.ok());
    const std::string_view text{"hello, disk"};
    CHECK(house::platform::write_all(pipe.write_fd(), text) == takt::Status::kOk);

    std::array<char, 64> buffer{};
    const ::ssize_t count{::read(pipe.read_fd(), buffer.data(), buffer.size())};
    REQUIRE(count == static_cast<::ssize_t>(text.size()));
    const std::string_view read_back{buffer.data(), static_cast<std::size_t>(count)};
    CHECK(read_back == text);
}

TEST_CASE(write_all_of_nothing_succeeds) {
    const Pipe pipe;
    REQUIRE(pipe.ok());
    CHECK(house::platform::write_all(pipe.write_fd(), std::string_view{}) == takt::Status::kOk);
}

TEST_CASE(write_all_reports_a_closed_reader) {
    const IgnoreSigpipe ignore;
    Pipe pipe;
    REQUIRE(pipe.ok());
    pipe.close_read();
    CHECK(house::platform::write_all(pipe.write_fd(), "nobody listens") == takt::Status::kDisconnected);
}

TEST_CASE(write_all_reports_a_bad_descriptor) {
    CHECK(house::platform::write_all(-1, "text") == takt::Status::kSystemError);
}

TEST_CASE(is_terminal_is_false_for_a_pipe_and_a_bad_descriptor) {
    const Pipe pipe;
    REQUIRE(pipe.ok());
    CHECK(!house::platform::is_terminal(pipe.read_fd()));
    CHECK(!house::platform::is_terminal(pipe.write_fd()));
    CHECK(!house::platform::is_terminal(-1));
}
