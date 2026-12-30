#include "cli/cancel.hpp"

#include <array>
#include <csignal>

namespace house::cli {

namespace {

// A lock-free atomic is safe to store from a signal handler.
std::atomic<bool> g_cancel{false};
static_assert(std::atomic<bool>::is_always_lock_free, "the cancel flag must be lock-free");

extern "C" void on_cancel_signal(const int signal_number) noexcept {
    static_cast<void>(signal_number);
    g_cancel.store(true, std::memory_order_relaxed);
}

}  // namespace

void install_cancel_handlers() noexcept {
    struct sigaction action{};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): sigaction's handler member is a union by POSIX
    action.sa_handler = on_cancel_signal;
    static_cast<void>(::sigemptyset(&action.sa_mask));
    action.sa_flags = 0;
    constexpr std::array<int, 3U> kSignals{SIGINT, SIGTERM, SIGHUP};
    for (const int signal_number : kSignals) {
        static_cast<void>(::sigaction(signal_number, &action, nullptr));
    }
}

const std::atomic<bool>& cancel_flag() noexcept {
    return g_cancel;
}

IgnoreInterrupts::IgnoreInterrupts() noexcept {
    struct sigaction ignore{};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): sigaction's handler member is a union by POSIX
    ignore.sa_handler = SIG_IGN;
    static_cast<void>(::sigemptyset(&ignore.sa_mask));
    static_cast<void>(::sigaction(SIGINT, &ignore, &interrupt_));
    static_cast<void>(::sigaction(SIGQUIT, &ignore, &quit_));
}

IgnoreInterrupts::~IgnoreInterrupts() {
    static_cast<void>(::sigaction(SIGINT, &interrupt_, nullptr));
    static_cast<void>(::sigaction(SIGQUIT, &quit_, nullptr));
}

}  // namespace house::cli
