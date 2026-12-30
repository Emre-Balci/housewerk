#include "core/store/servers.hpp"

#include <sys/types.h>

#include <utility>

#include "core/store/atomic_file.hpp"
#include "core/text.hpp"

namespace house::core {

namespace {

constexpr mode_t kFileMode{0600};
constexpr std::size_t kMaxFileBytes{std::size_t{64U} << 10U};
/// Lines of the list file looked at: the file holds kMaxRecentHosts, a hand-edited one may hold comments.
constexpr std::size_t kMaxLines{1000U};
constexpr std::string_view kPlainWord{"ssh"};
constexpr std::string_view kSudoWord{"sudo"};

[[nodiscard]] bool allowed(const char c) noexcept {
    const bool letter{((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z'))};
    const bool digit{(c >= '0') && (c <= '9')};
    const std::string_view others{".-_@:/[]%"};
    return letter || digit || (others.find(c) != std::string_view::npos);
}

[[nodiscard]] std::string_view trimmed(std::string_view text) noexcept {
    const std::size_t first{text.find_first_not_of(" \t\r")};
    if (first == std::string_view::npos) {
        return std::string_view{};
    }
    const std::size_t last{text.find_last_not_of(" \t\r")};
    return text.substr(first, (last - first) + 1U);
}

}  // namespace

std::string destination_problem(const std::string_view destination) {
    std::string problem{};
    if (destination.empty()) {
        problem = std::string{tr("Type the server's name, as for ssh.")};
    } else if (destination.size() > kMaxDestination) {
        problem = std::string{tr("The name is too long.")};
    } else if (destination.front() == '-') {
        problem = std::string{tr("The name cannot start with a dash.")};
    } else {
        for (const char c : destination) {
            if (problem.empty() && !allowed(c)) {
                problem = std::string{tr("Only letters, digits and . - _ @ : / [ ] % can be in the name.")};
            }
        }
    }
    return problem;
}

void remember_host(std::vector<RemoteHost>& recent, RemoteHost host) {
    std::vector<RemoteHost> kept{};
    kept.reserve(kMaxRecentHosts);
    kept.push_back(std::move(host));
    for (RemoteHost& other : recent) {
        if ((kept.size() < kMaxRecentHosts) && (other != kept.front())) {
            kept.push_back(std::move(other));
        }
    }
    recent = std::move(kept);
}

std::vector<RemoteHost> parse_hosts(const std::string_view text) {
    std::vector<RemoteHost> hosts{};
    std::size_t start{0U};
    for (std::size_t line_count{0U}; (start < text.size()) && (line_count < kMaxLines); ++line_count) {
        std::size_t end{text.find('\n', start)};
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view line{trimmed(text.substr(start, end - start))};
        start = end + 1U;
        const std::size_t space{line.find_first_of(" \t")};
        if (line.empty() || (line.front() == '#') || (space == std::string_view::npos)) {
            continue;
        }
        const std::string_view word{line.substr(0U, space)};
        const std::string_view destination{trimmed(line.substr(space))};
        const bool known{(word == kPlainWord) || (word == kSudoWord)};
        if (known && destination_problem(destination).empty() && (hosts.size() < kMaxRecentHosts)) {
            RemoteHost host{std::string{destination}, word == kSudoWord};
            bool seen{false};
            for (const RemoteHost& other : hosts) {
                seen = seen || (other == host);
            }
            if (!seen) {
                hosts.push_back(std::move(host));
            }
        }
    }
    return hosts;
}

std::string format_hosts(const std::vector<RemoteHost>& hosts) {
    std::string text{
        "# Servers Housewerk connected to (the window, housewerk tui), newest first: `ssh <destination>` or `sudo "
        "<destination>`.\n"};
    for (const RemoteHost& host : hosts) {
        text += host.administrator ? kSudoWord : kPlainWord;
        text += ' ';
        text += host.destination;
        text += '\n';
    }
    return text;
}

takt::Status read_hosts(const std::string_view path, std::vector<RemoteHost>& hosts) {
    const Expected<std::string> read{read_small_file(path, kMaxFileBytes)};
    if (read.has_value()) {
        hosts = parse_hosts(read.value());
        return takt::Status::kOk;
    }
    hosts.clear();
    return (read.status() == takt::Status::kNotFound) ? takt::Status::kOk : read.status();
}

takt::Status write_hosts(const std::string_view path, const std::vector<RemoteHost>& hosts) {
    return write_file_atomically(path, format_hosts(hosts), kFileMode);
}

}  // namespace house::core
