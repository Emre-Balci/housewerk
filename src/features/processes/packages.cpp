#include "features/processes/packages.hpp"

#include <array>
#include <chrono>
#include <string_view>
#include <utility>

#include "platform/environment.hpp"
#include "platform/spawn.hpp"

namespace house::processes {

namespace {

constexpr std::size_t kMaxCached{4096U};
constexpr std::chrono::seconds kQueryTimeout{10};

[[nodiscard]] std::string find_manager() {
    constexpr std::array<std::string_view, 3U> kManagers{"dpkg", "rpm", "pacman"};
    for (const std::string_view name : kManagers) {
        const Expected<std::string> found{platform::find_program(name)};
        if (found.has_value()) {
            return found.value();
        }
    }
    return std::string{};
}

[[nodiscard]] bool run_query(const std::vector<std::string>& arguments, bool& ran) {
    platform::SpawnOptions options{};
    options.arguments = arguments;
    options.environment = platform::sanitized_environment(platform::process_variables(), {});
    options.timeout = kQueryTimeout;
    options.max_output = 65536U;
    platform::SpawnResult result{};
    const takt::Status status{platform::run_program(options, result)};
    ran = takt::is_ok(status) && !result.timed_out && (result.exit_code >= 0);
    return result.succeeded();
}

[[nodiscard]] std::vector<std::string> arguments_for(const std::string& manager, const std::string& path) {
    const std::string_view name{std::string_view{manager}.substr(manager.rfind('/') + 1U)};
    if (name == "dpkg") {
        return {manager, "-S", path};
    }
    if (name == "rpm") {
        return {manager, "-qf", "--quiet", path};
    }
    return {manager, "-Qqo", path};
}

/// On a merged /usr, dpkg knows /bin/x as /bin/x or /usr/bin/x, whichever the package shipped.
[[nodiscard]] std::string other_spelling(const std::string& path) {
    constexpr std::string_view kUsr{"/usr"};
    if (path.compare(0U, kUsr.size() + 1U, "/usr/") == 0) {
        return path.substr(kUsr.size());
    }
    if ((path.compare(0U, 5U, "/bin/") == 0) || (path.compare(0U, 6U, "/sbin/") == 0) ||
        (path.compare(0U, 5U, "/lib/") == 0)) {
        return std::string{kUsr} + path;
    }
    return std::string{};
}

}  // namespace

PackageLookup::PackageLookup(OwnerQuery query) : PackageLookup(find_manager(), std::move(query)) {}

PackageLookup::PackageLookup(std::string manager, OwnerQuery query)
    : manager_{std::move(manager)}, query_{query ? std::move(query) : OwnerQuery{run_query}} {}

Ownership PackageLookup::owner(const std::string& path) {
    const auto known{cache_.find(path)};
    if (known != cache_.end()) {
        return known->second;
    }
    const Ownership answer{ask(path)};
    if (cache_.size() < kMaxCached) {
        cache_.emplace(path, answer);
    }
    return answer;
}

Ownership PackageLookup::ask(const std::string& path) {
    if (manager_.empty() || path.empty() || (path.front() != '/')) {
        return Ownership::kUnknown;
    }
    bool ran{false};
    if (query_(arguments_for(manager_, path), ran)) {
        return Ownership::kPackaged;
    }
    if (!ran) {
        return Ownership::kUnknown;
    }
    const std::string other{other_spelling(path)};
    if (!other.empty()) {
        bool ran_other{false};
        if (query_(arguments_for(manager_, other), ran_other)) {
            return Ownership::kPackaged;
        }
    }
    return Ownership::kNotPackaged;
}

}  // namespace house::processes
