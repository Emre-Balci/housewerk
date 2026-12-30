#include "platform/raw_terminal.hpp"

#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <string_view>
#include <vector>

#include "platform/output.hpp"

namespace house::platform {

namespace {

/// The alternate screen (and the cursor shown again when leaving it).
constexpr std::string_view kEnterAlternate{"\x1b[?1049h"};
constexpr std::string_view kLeaveAlternate{"\x1b[?25h\x1b[?1049l"};
constexpr std::size_t kReadChunk{4096U};

}  // namespace

RawTerminal::~RawTerminal() {
    restore();
}

takt::Status RawTerminal::enter(const int input, const int output) noexcept {
    if (active_) {
        return takt::Status::kOk;
    }
    termios settings{};
    if (::tcgetattr(input, &settings) != 0) {
        return (errno == ENOTTY) ? takt::Status::kInvalidArgument : takt::Status::kSystemError;
    }
    saved_ = settings;
    // As cfmakeraw(), which musl and glibc both have but POSIX does not: no echo, no line editing, no signals from
    // keys, no flow control (Ctrl+S, Ctrl+Q), no translation of CR to NL, 8-bit characters.
    settings.c_iflag &= ~static_cast<tcflag_t>(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    settings.c_oflag &= ~static_cast<tcflag_t>(OPOST);
    settings.c_lflag &= ~static_cast<tcflag_t>(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    settings.c_cflag &= ~static_cast<tcflag_t>(CSIZE | PARENB);
    settings.c_cflag |= static_cast<tcflag_t>(CS8);
    settings.c_cc[VMIN] = 0;
    settings.c_cc[VTIME] = 0;
    if (::tcsetattr(input, TCSAFLUSH, &settings) != 0) {
        return takt::Status::kSystemError;
    }
    input_ = input;
    output_ = output;
    active_ = true;
    static_cast<void>(write_all(output_, kEnterAlternate));  // cosmetic: the screen only looks different
    return takt::Status::kOk;
}

void RawTerminal::restore() noexcept {
    if (!active_) {
        return;
    }
    static_cast<void>(write_all(output_, kLeaveAlternate));      // cosmetic: the screen only looks different
    static_cast<void>(::tcsetattr(input_, TCSAFLUSH, &saved_));  // the terminal may be gone
    active_ = false;
}

bool terminal_size(const int fd, std::uint32_t& rows, std::uint32_t& columns) noexcept {
    winsize size{};
    if ((::ioctl(fd, TIOCGWINSZ, &size) != 0) || (size.ws_row == 0U) || (size.ws_col == 0U)) {
        return false;
    }
    rows = size.ws_row;
    columns = size.ws_col;
    return true;
}

takt::Status read_input(const int fd, const std::chrono::milliseconds timeout, const std::size_t max_bytes,
                        std::string& bytes) {
    pollfd wanted{};
    wanted.fd = fd;
    wanted.events = POLLIN;
    const int ready{::poll(&wanted, 1U, static_cast<int>(timeout.count()))};
    if (ready < 0) {
        return (errno == EINTR) ? takt::Status::kInterrupted : takt::Status::kSystemError;
    }
    if (ready == 0) {
        return takt::Status::kTimeout;
    }
    std::vector<char> buffer(kReadChunk);
    const ssize_t count{::read(fd, buffer.data(), std::min(buffer.size(), max_bytes))};
    if (count < 0) {
        return (errno == EINTR) ? takt::Status::kInterrupted : takt::Status::kSystemError;
    }
    if (count == 0) {
        return takt::Status::kDisconnected;  // ready, yet nothing: the end of the input (a terminal that hung up)
    }
    bytes.append(buffer.data(), static_cast<std::size_t>(count));
    return takt::Status::kOk;
}

}  // namespace house::platform
