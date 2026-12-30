#include "platform/output.hpp"

#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstddef>

namespace house::platform {

takt::Status write_all(const int fd, const std::string_view text) noexcept {
    takt::Status status{takt::Status::kOk};
    std::size_t written{0U};
    // Each pass writes at least one byte or ends the loop on an error. EINTR repeats the pass without progress, but
    // only as often as signals arrive, and kMaxInterruptions bounds that too.
    constexpr std::size_t kMaxInterruptions{1000U};
    std::size_t interruptions{0U};
    while (takt::is_ok(status) && (written < text.size())) {
        const ssize_t result{::write(fd, text.data() + written, text.size() - written)};
        if (result > 0) {
            written += static_cast<std::size_t>(result);
        } else if ((result < 0) && (errno == EINTR) && (interruptions < kMaxInterruptions)) {
            ++interruptions;
        } else if ((result < 0) && (errno == EPIPE)) {
            status = takt::Status::kDisconnected;
        } else {
            status = takt::Status::kSystemError;
        }
    }
    return status;
}

void ignore_broken_pipes() noexcept {
    struct sigaction action{};
    action.sa_handler = SIG_IGN;  // NOLINT(cppcoreguidelines-pro-type-union-access): sigaction's own layout
    static_cast<void>(::sigemptyset(&action.sa_mask));          // cannot fail
    static_cast<void>(::sigaction(SIGPIPE, &action, nullptr));  // cannot fail: SIGPIPE may be ignored
}

bool is_terminal(const int fd) noexcept {
    return ::isatty(fd) == 1;
}

std::uint32_t terminal_width(const int fd) noexcept {
    struct winsize size{};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): ioctl is the only way to ask a terminal's size
    const bool known{(::ioctl(fd, TIOCGWINSZ, &size) == 0) && (size.ws_col != 0U)};
    return known ? static_cast<std::uint32_t>(size.ws_col) : 0U;
}

takt::Status read_line(const int fd, const std::size_t max_bytes, std::string& line) {
    // A line longer than this is cut here even before its newline: input is bounded whoever sends it.
    constexpr std::size_t kMaxConsumed{std::size_t{1U} << 20U};
    line.clear();
    takt::Status status{takt::Status::kOk};
    bool done{false};
    std::size_t consumed{0U};
    while (!done && (consumed < kMaxConsumed)) {
        char character{'\0'};
        const ssize_t count{::read(fd, &character, 1U)};
        if (count == 1) {
            ++consumed;
            if (character == '\n') {
                done = true;
            } else if (line.size() < max_bytes) {
                line += character;
            } else {
                // Past the limit: dropped.
            }
        } else if (count == 0) {
            status = (consumed == 0U) ? takt::Status::kNotFound : takt::Status::kOk;
            done = true;
        } else {
            status = (errno == EINTR) ? takt::Status::kInterrupted : takt::Status::kSystemError;
            done = true;
        }
    }
    if (takt::is_ok(status) && !line.empty() && (line.back() == '\r')) {
        line.pop_back();
    }
    return status;
}

takt::Status read_all(const int fd, const std::size_t max_bytes, std::string& text) {
    constexpr std::size_t kChunk{65536U};
    constexpr std::size_t kMaxInterruptions{1000U};
    text.clear();
    takt::Status status{takt::Status::kOk};
    std::size_t interruptions{0U};
    bool done{false};
    // Each pass reads at least one byte, ends, or counts an interruption: bounded by max_bytes and kMaxInterruptions.
    while (!done) {
        const std::size_t used{text.size()};
        text.resize(used + kChunk);
        const ssize_t count{::read(fd, &text[used], kChunk)};
        text.resize(used + ((count > 0) ? static_cast<std::size_t>(count) : 0U));
        if (count == 0) {
            done = true;
        } else if (count > 0) {
            if (text.size() > max_bytes) {
                status = takt::Status::kResourceLimit;
                done = true;
            }
        } else if ((errno == EINTR) && (interruptions < kMaxInterruptions)) {
            ++interruptions;
        } else {
            status = takt::Status::kSystemError;
            done = true;
        }
    }
    if (!takt::is_ok(status)) {
        text.clear();
    }
    return status;
}

}  // namespace house::platform
