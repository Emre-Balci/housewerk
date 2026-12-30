/// @file cancel.hpp
/// @brief Ctrl+C as cancel: SIGINT, SIGTERM and SIGHUP set a flag the engine checks before each step. Steps that must
///        not be cut short (removing packages) ignore it and finish; then the command stops and exits with 4.

#ifndef HOUSE_CLI_CANCEL_HPP
#define HOUSE_CLI_CANCEL_HPP

#include <csignal>

#include <atomic>

namespace house::cli {

/// Installs the handlers (without SA_RESTART, so a prompt waiting for input returns at once). Call once, early.
void install_cancel_handlers() noexcept;

/// The flag the handlers set; the engine and the prompt read it.
[[nodiscard]] const std::atomic<bool>& cancel_flag() noexcept;

/// While it lives, SIGINT and SIGQUIT are ignored by this process, as system() does while a program it started runs
/// at the terminal (`ssh -t` from the TUI): a Ctrl+C typed there is that program's, and must not cancel Housewerk.
/// SIGTERM and SIGHUP still set the cancel flag. The program itself gets default handling (run_interactive()).
class IgnoreInterrupts final {
public:
    IgnoreInterrupts() noexcept;
    ~IgnoreInterrupts();
    IgnoreInterrupts(const IgnoreInterrupts&) = delete;
    IgnoreInterrupts& operator=(const IgnoreInterrupts&) = delete;
    IgnoreInterrupts(IgnoreInterrupts&&) = delete;
    IgnoreInterrupts& operator=(IgnoreInterrupts&&) = delete;

private:
    struct sigaction interrupt_{};
    struct sigaction quit_{};
};

}  // namespace house::cli

#endif  // HOUSE_CLI_CANCEL_HPP
