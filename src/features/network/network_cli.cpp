// `housewerk network [--usage] [--ports] [--connections] [--who] [--seconds=N] [--top=N] [--all] [--json]` and
// `housewerk network --watch [--seconds=N] [--count=N] [--top=N] [--json]` (docs/FEATURES.md, 9, item 11), which only
// read; and `housewerk close-connection --local=A --remote=B [--yes]`, which closes the one connection named (root).

#include "features/network/network_cli.hpp"

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <string_view>
#include <thread>

#include "cli/live_screen.hpp"
#include "cli/prompt.hpp"
#include "core/clock.hpp"
#include "core/text.hpp"
#include "features/network/close_connection.hpp"
#include "features/network/network.hpp"
#include "features/network/network_format.hpp"
#include "features/network/network_watch.hpp"
#include "platform/sock_diag.hpp"
#include "platform/users.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::uint32_t kDefaultSeconds{1U};
constexpr std::uint32_t kMaxSeconds{60U};
/// Rows of programs on the live screen by default.
constexpr std::size_t kDefaultWatchTop{10U};
/// The most samples of one watch: the bound of its loop (more than three years at one a second).
constexpr std::uint64_t kMaxWatchSamples{100000000U};

[[nodiscard]] std::string usage() {
    return fill(std::string{tr("[--usage] [--ports] [--connections] [--who] [--seconds=0..{0}] [--top=N] [--all] "
                               "[--json], or --watch [--seconds=1..{0}] [--count=N] [--top=N] [--json]")},
                {std::to_string(kMaxSeconds)});
}

/// What both forms of the command read from their options.
struct NetworkOptions final {
    network::Sections sections;
    bool watch{false};
    bool all{false};
    bool json{false};
    std::uint32_t seconds{0U};
    std::size_t top{0U};
    std::uint64_t count{0U};  ///< --watch: samples to take; 0 until Ctrl+C
};

/// @return false (the error written) for an unknown option, a value out of range, or options of the other form.
[[nodiscard]] bool read_options(const CliContext& context, const takt::CommandArguments& arguments,
                                NetworkOptions& options) {
    options.sections.usage = arguments.has_flag("usage");
    options.sections.ports = arguments.has_flag("ports");
    options.sections.connections = arguments.has_flag("connections");
    options.sections.who = arguments.has_flag("who");
    options.watch = arguments.has_flag("watch");
    options.all = arguments.has_flag("all");
    options.json = arguments.has_flag("json");
    const network::Sections shown{options.sections.or_all()};
    // Rates need two snapshots: by default one second apart when they are shown (usage, connections, the watch).
    const bool rates_shown{options.watch || shown.usage || shown.connections};
    const takt::Result<std::uint32_t> seconds{
        arguments.unsigned_option<std::uint32_t>("seconds", rates_shown ? kDefaultSeconds : 0U)};
    const takt::Result<std::size_t> top{
        arguments.unsigned_option<std::size_t>("top", options.watch ? kDefaultWatchTop : network::kDefaultTop)};
    const takt::Result<std::uint64_t> count{arguments.unsigned_option<std::uint64_t>("count", 0U)};
    const bool has_count{arguments.option("count").has_value()};
    std::size_t known{(arguments.option("seconds").has_value() ? 1U : 0U) +
                      (arguments.option("top").has_value() ? 1U : 0U) + (has_count ? 1U : 0U)};
    for (const bool flag : {options.sections.usage, options.sections.ports, options.sections.connections,
                            options.sections.who, options.watch, options.all, options.json}) {
        known += flag ? 1U : 0U;
    }
    bool valid{seconds.has_value() && (seconds.value() <= kMaxSeconds) && top.has_value() && (top.value() >= 1U) &&
               (top.value() <= network::kMaxTop) && count.has_value() && (count.value() <= kMaxWatchSamples) &&
               (known == arguments.tokens().size())};
    // The watch shows its own parts, and each of its samples needs an interval; --count is the watch's only.
    valid = valid && (options.watch ? (!options.sections.any() && (seconds.value() >= 1U)) : !has_count);
    if (!valid) {
        context.error(fill(tr("error: network takes {0}"), {usage()}));
        return false;
    }
    options.seconds = seconds.value();
    options.top = top.value();
    options.count = count.value();
    return true;
}

[[nodiscard]] network::ReportOptions report_options(const platform::SystemRoots& roots, const bool all) {
    network::ReportOptions options{};
    options.all = all;
    options.root = ::geteuid() == 0U;
    options.uid = ::getuid();
    Expected<std::vector<platform::Account>> accounts{platform::read_accounts(roots)};
    if (accounts.has_value()) {
        options.accounts = accounts.take();
    }
    return options;
}

void want_root_for(CliContext& context, const network::ReportOptions& options, const std::size_t hidden,
                   const bool json) {
    if (!json && !options.root && (hidden > 0U)) {
        context.want_root(
            fill(tr("The programs behind {0} sockets of other users are hidden."), {std::to_string(hidden)}));
    }
}

[[nodiscard]] takt::Status run_report(CliContext& context, const NetworkOptions& choice,
                                      const takt::CommandOutput& out) {
    const platform::SystemRoots roots{};
    const network::ReportOptions options{report_options(roots, choice.all)};
    const network::SnapshotOptions snapshot_options{};
    network::Snapshot first{};
    const bool sampled{choice.seconds > 0U};
    if (sampled) {
        first = network::take_snapshot(roots, snapshot_options);
        wait_live(context, choice.seconds);
        if (context.cancelled()) {
            context.set_outcome(ExitCode::kCancelled);
            return takt::Status::kOk;
        }
    }
    const network::Snapshot second{network::take_snapshot(roots, snapshot_options)};
    const Expected<std::vector<platform::LoginRecord>> logins{platform::read_logins(roots)};
    const network::Report report{network::build_report(sampled ? &first : nullptr, second, logins, options)};
    out.line(choice.json ? network::render_json(report, choice.sections, choice.top)
                         : network::render_text(report, choice.sections, choice.top, core::wall_now()));
    want_root_for(context, options, report.hidden_sockets, choice.json);
    return (report.has_tcp || report.has_interfaces) ? takt::Status::kOk : takt::Status::kNotSupported;
}

/// `network --watch`: a sample every interval until --count samples or Ctrl+C. On a terminal (without --json) the
/// screen is redrawn; otherwise each sample is one line (of JSON with --json), for a pipe or a log.
[[nodiscard]] takt::Status run_watch(CliContext& context, const NetworkOptions& choice,
                                     const takt::CommandOutput& out) {
    const platform::SystemRoots roots{};
    const network::ReportOptions options{report_options(roots, false)};
    const network::SnapshotOptions snapshot_options{};
    // Who is logged in is not part of the watch: no utmp read at each sample.
    const Expected<std::vector<platform::LoginRecord>> no_logins{
        Expected<std::vector<platform::LoginRecord>>::failure(takt::Status::kNotFound)};
    const bool redraw{context.terminal.output && !choice.json};
    const std::uint64_t limit{(choice.count == 0U) ? kMaxWatchSamples : choice.count};
    network::WatchHistory history{};
    std::size_t hidden{0U};
    bool any{false};
    if (redraw) {
        out.write(live_screen_start());
    }
    network::Snapshot previous{network::take_snapshot(roots, snapshot_options)};
    for (std::uint64_t taken{0U}; (taken < limit) && !context.cancelled(); ++taken) {
        wait_live(context, choice.seconds);
        if (context.cancelled()) {
            break;
        }
        network::Snapshot now{network::take_snapshot(roots, snapshot_options)};
        const network::Report report{network::build_report(&previous, now, no_logins, options)};
        any = any || report.has_interfaces || report.has_tcp;
        const network::WatchSample sample{network::watch_sample(report, core::wall_now(), choice.top)};
        history.add(sample);
        hidden = sample.hidden_sockets;
        if (choice.json) {
            out.line(network::render_watch_json(sample));
        } else if (redraw) {
            out.write(
                live_frame(network::render_watch_screen(sample, history, choice.seconds, context.terminal.width)));
        } else {
            out.line(network::render_watch_line(sample));
        }
        previous = std::move(now);
    }
    if (redraw) {
        out.write(live_screen_end());
    }
    want_root_for(context, options, hidden, choice.json);
    return (any || context.cancelled()) ? takt::Status::kOk : takt::Status::kNotSupported;
}

/// `close-connection --local=A --remote=B [--yes]`: looks the connection up again, refuses what must not be closed,
/// needs root, asks (or takes --yes), then closes it with its cookie (features/network/close_connection.hpp).
[[nodiscard]] takt::Status run_close(CliContext& context, const takt::CommandArguments& arguments,
                                     const takt::CommandOutput& out) {
    const bool yes{arguments.has_flag("yes")};
    const auto local_text{arguments.option("local")};
    const auto remote_text{arguments.option("remote")};
    const std::size_t known{(yes ? 1U : 0U) + (local_text.has_value() ? 1U : 0U) + (remote_text.has_value() ? 1U : 0U)};
    if (!local_text.has_value() || !remote_text.has_value() || (known != arguments.tokens().size())) {
        context.error(
            std::string{tr("error: close-connection takes --local=ADDRESS:PORT --remote=ADDRESS:PORT [--yes] "
                           "(both ends as `housewerk network --connections` shows them)")});
        return takt::Status::kInvalidArgument;
    }
    const Expected<network::Endpoint> local{network::parse_endpoint(local_text.value())};
    const Expected<network::Endpoint> remote{network::parse_endpoint(remote_text.value())};
    if (!local.has_value() || !remote.has_value()) {
        context.error(
            std::string{tr("error: close-connection: an end is an IP address and a port, such as "
                           "192.0.2.10:40000 or [2001:db8::1]:443")});
        return takt::Status::kInvalidArgument;
    }
    const platform::SystemRoots roots{};
    const network::Snapshot snapshot{network::take_snapshot(roots, network::SnapshotOptions{})};
    network::CloseTarget target{};
    if (!network::find_connection(snapshot, local.value(), remote.value(), target)) {
        context.error(fill(tr("error: there is no TCP connection {0} -> {1} now (see housewerk network --connections)"),
                           {network::endpoint_text(local.value()), network::endpoint_text(remote.value())}));
        return takt::Status::kNotFound;
    }
    const std::string refusal{network::close_refusal(target, network::ancestor_pids(roots, ::getpid()))};
    if (!refusal.empty()) {
        context.error(fill(tr("error: {0} is not closed: {1}"), {network::target_text(target), refusal}));
        return takt::Status::kInvalidArgument;
    }
    if (::geteuid() != 0U) {
        // Asked before the question: closing needs CAP_NET_ADMIN, and run as root the same words ask again.
        out.line(fill(tr("Only root may close {0}."), {network::target_text(target)}));
        context.want_root(std::string{tr("Closing a connection needs root.")});
        return takt::Status::kPermissionDenied;
    }
    if (!yes) {
        const Answer answer{
            confirm(fill(tr("Close {0}? The program sees it reset."), {network::target_text(target)}), context, out)};
        if (answer == Answer::kNoTerminal) {
            out.line(tr("nothing done: run with --yes to close a connection without a terminal"));
            context.set_outcome(ExitCode::kAborted);
            return takt::Status::kOk;
        }
        if (answer == Answer::kCancelled) {
            return takt::Status::kInterrupted;
        }
        if (answer != Answer::kYes) {
            out.line(tr("Nothing done."));
            context.set_outcome(ExitCode::kAborted);
            return takt::Status::kOk;
        }
    }
    takt::Status status{takt::Status::kOk};
    out.line(network::close_connection(target, platform::destroy_socket, status));
    return status;
}

[[nodiscard]] takt::Status run_network(CliContext& context, const takt::CommandArguments& arguments,
                                       const takt::CommandOutput& out) {
    NetworkOptions choice{};
    if (!read_options(context, arguments, choice)) {
        return takt::Status::kInvalidArgument;
    }
    return choice.watch ? run_watch(context, choice, out) : run_report(context, choice, out);
}

}  // namespace

takt::Status register_network_commands(CliContext& context) noexcept {
    const takt::Status status{context.commands.add(
        "close-connection",
        tr("Closes the TCP connection you name by both its ends (root; asks first; refuses ports and your own "
           "session)"),
        tr("--local=ADDRESS:PORT --remote=ADDRESS:PORT [--yes]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_close(context, arguments, out);
        })};
    if (!takt::is_ok(status)) {
        return status;
    }
    return context.commands.add(
        "network",
        tr("Shows the network: traffic per interface and program, ports in use, connections, who is connected; "
           "--watch follows it live (changes nothing)"),
        tr("[--usage] [--ports] [--connections] [--who] [--watch] [--seconds=N] [--count=N] [--top=N] [--all] "
           "[--json]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_network(context, arguments, out);
        });
}

}  // namespace house::cli
