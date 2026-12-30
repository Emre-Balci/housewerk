#include "features/fleet/fleet.hpp"

#include <algorithm>
#include <array>
#include <thread>
#include <utility>

#include "core/store/servers.hpp"
#include "core/text.hpp"

namespace house::fleet {

using core::fill;
using core::tr;

namespace {

/// ssh's exit code when it, not the remote command, failed.
constexpr int kSshFailed{255};
/// The shell's exit code for a command not found.
constexpr int kNotFound{127};
/// Housewerk's exit code for a bad command line (an older Housewerk without `summary`).
constexpr int kBadArguments{2};
/// Bytes of output kept: a summary is a few KiB.
constexpr std::size_t kMaxOutput{std::size_t{4U} << 20U};
constexpr std::array<const char*, 8U> kKeptVariables{"HOME", "USER",          "LOGNAME",         "PATH",
                                                     "LANG", "SSH_AUTH_SOCK", "XDG_RUNTIME_DIR", "KRB5CCNAME"};

[[nodiscard]] bool is_space(const char c) noexcept {
    return (c == ' ') || (c == '\t') || (c == '\r') || (c == '\n');
}

[[nodiscard]] std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1U);
    }
    return text;
}

/// Adds @p word to @p hosts (once), or a problem to @p problems.
void add_host(const std::string_view word, std::vector<std::string>& hosts, std::vector<std::string>& problems) {
    const std::string destination{word};
    const std::string problem{core::destination_problem(destination)};
    if (!problem.empty()) {
        problems.push_back(fill(tr("{0}: {1}"), {destination, problem}));
    } else if (std::find(hosts.begin(), hosts.end(), destination) != hosts.end()) {
        // Named twice: asked once.
    } else if (hosts.size() >= kMaxHosts) {
        problems.push_back(fill(tr("{0}: more than {1} servers"), {destination, std::to_string(kMaxHosts)}));
    } else {
        hosts.push_back(destination);
    }
}

/// @return the last line of @p text that is not blank, cut at kMaxProblem.
[[nodiscard]] std::string last_line(const std::string_view text) {
    std::string_view rest{trim(text)};
    const std::size_t newline{rest.rfind('\n')};
    if (newline != std::string_view::npos) {
        rest = trim(rest.substr(newline + 1U));
    }
    return std::string{rest.substr(0U, kMaxProblem)};
}

[[nodiscard]] std::string ssh_problem(std::string line) {
    constexpr std::string_view kOwnPrefix{"ssh: "};
    if (line.compare(0U, kOwnPrefix.size(), kOwnPrefix) == 0) {
        line.erase(0U, kOwnPrefix.size());
    }
    std::string problem{fill(tr("ssh: {0}"), {line})};
    if ((line.find("Permission denied") != std::string::npos) ||
        (line.find("Host key verification failed") != std::string::npos)) {
        problem +=
            tr(" (fleet signs in only with an ssh key or ssh-agent, to a server already in known_hosts: "
               "connect once with ssh in a terminal)");
    }
    return problem;
}

[[nodiscard]] std::string exit_problem(const bool sudo, const platform::SpawnResult& result) {
    const std::string line{last_line(result.errors)};
    if (result.exit_code == kSshFailed) {
        return ssh_problem(line);
    }
    if (sudo && (result.errors.find("sudo:") != std::string::npos)) {
        return fill(tr("sudo asks for a password there: allow housewerk without one, or leave out --sudo ({0})"),
                    {line});
    }
    if (result.exit_code == kNotFound) {
        return std::string{tr("housewerk is not installed there (or not in the PATH of an ssh command)")};
    }
    if (result.exit_code == kBadArguments) {
        return fill(tr("Housewerk there refused `summary`: it may be older than this one ({0})"), {line});
    }
    return fill(tr("housewerk ended with code {0} there: {1}"), {std::to_string(result.exit_code), line});
}

}  // namespace

void parse_hosts(const std::string_view text, std::vector<std::string>& hosts, std::vector<std::string>& problems) {
    std::size_t start{0U};
    // Each pass takes one line: at most text.size() + 1 passes.
    for (std::size_t pass{0U}; (start <= text.size()) && (pass <= text.size()); ++pass) {
        std::size_t end{text.find('\n', start)};
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line{text.substr(start, end - start)};
        start = end + 1U;
        const std::size_t comment{line.find('#')};
        if (comment != std::string_view::npos) {
            line = line.substr(0U, comment);
        }
        line = trim(line);
        const std::size_t space{line.find_first_of(" \t")};
        if (!line.empty()) {
            add_host(line.substr(0U, space), hosts, problems);
        }
    }
}

void parse_host_list(const std::string_view list, std::vector<std::string>& hosts, std::vector<std::string>& problems) {
    std::size_t start{0U};
    // Each pass takes one word: at most list.size() + 1 passes.
    for (std::size_t pass{0U}; (start <= list.size()) && (pass <= list.size()); ++pass) {
        std::size_t end{list.find_first_of(", \t\n", start)};
        if (end == std::string_view::npos) {
            end = list.size();
        }
        const std::string_view word{list.substr(start, end - start)};
        start = end + 1U;
        if (!word.empty()) {
            add_host(word, hosts, problems);
        }
    }
}

std::vector<std::string> ssh_arguments(const std::string_view destination, const bool sudo,
                                       const std::string_view ssh_program) {
    // `--` ends ssh's options, so the destination is never read as one (destination_problem refuses a dash too).
    std::vector<std::string> arguments{std::string{ssh_program},
                                       "-T",
                                       "-o",
                                       "BatchMode=yes",
                                       "-o",
                                       "ConnectTimeout=20",
                                       "-o",
                                       "ServerAliveInterval=15",
                                       "-o",
                                       "ServerAliveCountMax=4",
                                       "-o",
                                       "ClearAllForwardings=yes",
                                       "--",
                                       std::string{destination}};
    if (sudo) {
        arguments.emplace_back("sudo");
        arguments.emplace_back("-n");
    }
    arguments.emplace_back("housewerk");
    arguments.emplace_back("summary");
    arguments.emplace_back("--json");
    return arguments;
}

platform::Variables ssh_environment(const platform::Variables& from) {
    platform::Variables environment{};
    for (const char* const name : kKeptVariables) {
        const auto found{from.find(name)};
        if (found != from.end()) {
            environment.insert(*found);
        }
    }
    return environment;
}

HostResult interpret(const std::string_view destination, const bool sudo, const takt::Status ran,
                     const platform::SpawnResult& result) {
    HostResult host{};
    host.destination = std::string{destination};
    if (!takt::is_ok(ran)) {
        host.problem = fill(tr("ssh could not be started ({0})"), {takt::to_string(ran)});
    } else if (result.cancelled) {
        host.problem = std::string{tr("cancelled")};
    } else if (result.timed_out) {
        host.problem = std::string{tr("no answer in time (--timeout)")};
    } else if (result.exit_code != 0) {
        host.problem = exit_problem(sudo, result);
    } else {
        Expected<core::MachineSummary> summary{core::parse_summary(result.output)};
        if (summary.has_value()) {
            host.summary = summary.take();
            host.answered = true;
        } else if (summary.status() == takt::Status::kNotSupported) {
            host.problem = std::string{tr("it answered in a newer format: update Housewerk here")};
        } else {
            host.problem = std::string{tr("its answer could not be read (is Housewerk there older than this one?)")};
        }
    }
    return host;
}

std::vector<HostResult> run_fleet(const FleetOptions& options) {
    const std::size_t count{std::min(options.hosts.size(), kMaxHosts)};
    std::vector<HostResult> results(count);
    std::atomic<std::size_t> next{0U};
    const std::string ssh{options.ssh_program.empty() ? std::string{core::kSshProgram} : options.ssh_program};
    const auto work{[&]() noexcept {
        // Each pass takes one host: at most count passes per worker.
        for (std::size_t pass{0U}; pass < count; ++pass) {
            const std::size_t index{next.fetch_add(1U)};
            if (index >= count) {
                break;
            }
            const std::string& destination{options.hosts[index]};
            platform::SpawnOptions spawn{};
            spawn.arguments = ssh_arguments(destination, options.sudo, ssh);
            spawn.environment = options.environment;
            spawn.timeout = options.timeout;
            spawn.max_output = kMaxOutput;
            spawn.cancel = options.cancel;
            platform::SpawnResult result{};
            const takt::Status ran{platform::run_program(spawn, result)};
            results[index] = interpret(destination, options.sudo, ran, result);
        }
    }};
    const std::size_t threads{std::min(std::max(options.parallel, std::size_t{1U}), std::max(count, std::size_t{1U}))};
    std::vector<std::thread> workers{};
    for (std::size_t index{0U}; (index < threads) && (index < kMaxParallel); ++index) {
        workers.emplace_back(work);
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
    return results;
}

Totals add_up(const std::vector<HostResult>& results) {
    Totals totals{};
    for (const HostResult& result : results) {
        if (!result.answered) {
            ++totals.failed;
            continue;
        }
        ++totals.answered;
        const core::MachineSummary& summary{result.summary};
        totals.bytes += summary.bytes;
        totals.items += summary.items;
        for (const core::SummaryGroup& group : summary.groups) {
            totals.groups[group.group] += group.bytes;
        }
        totals.need_restart += (summary.restart.restarts() > 0U) ? 1U : 0U;
        totals.need_reboot += summary.restart.reboot ? 1U : 0U;
        totals.incomplete += summary.complete ? 0U : 1U;
    }
    return totals;
}

LowestSpace lowest_space(const core::MachineSummary& summary) {
    LowestSpace lowest{};
    bool any{false};
    for (const core::SummaryFileSystem& file_system : summary.file_systems) {
        if (file_system.total == 0U) {
            continue;
        }
        const std::uint64_t percent{(file_system.available * 100U) / file_system.total};
        if (!any || (percent < lowest.percent)) {
            lowest.mount = file_system.mount;
            lowest.percent = percent;
            lowest.available = file_system.available;
            any = true;
        }
    }
    return lowest;
}

}  // namespace house::fleet
