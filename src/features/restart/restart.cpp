#include "features/restart/restart.hpp"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <utility>

#include "core/store/atomic_file.hpp"
#include "platform/fs_list.hpp"
#include "platform/users.hpp"

namespace house::restart {

namespace {

constexpr std::size_t kMaxUnitName{255U};
/// Components of a cgroup path looked at: systemd's are a handful deep.
constexpr std::size_t kMaxComponents{64U};
/// Deleted files read per process before keeping the system's code.
constexpr std::size_t kMaxMappedFiles{256U};
constexpr std::size_t kMaxKernels{256U};
constexpr std::size_t kMaxReleaseBytes{256U};
constexpr std::size_t kMaxFlagBytes{65536U};
constexpr std::size_t kMaxFlagPackages{64U};
constexpr std::size_t kMaxFlagLines{4096U};
/// Characters of a version compared: far beyond any kernel release.
constexpr std::size_t kMaxVersionSteps{4096U};

constexpr std::array<std::string_view, 11U> kUnitSuffixes{".service", ".scope",  ".slice",    ".socket",
                                                          ".target",  ".mount",  ".timer",    ".path",
                                                          ".swap",    ".device", ".automount"};
constexpr std::array<std::string_view, 8U> kSystemFolders{"/usr/",    "/lib/", "/lib32/", "/lib64/",
                                                          "/libx32/", "/bin/", "/sbin/",  "/opt/"};
constexpr std::array<std::string_view, 4U> kContainerScopes{"docker-", "libpod-", "crio-", "cri-containerd-"};
/// System units whose restart ends sessions, the desktop or the network connection.
constexpr std::array<std::string_view, 12U> kCautionUnits{"dbus.service",
                                                          "dbus-broker.service",
                                                          "systemd-logind.service",
                                                          "display-manager.service",
                                                          "gdm.service",
                                                          "gdm3.service",
                                                          "sddm.service",
                                                          "lightdm.service",
                                                          "NetworkManager.service",
                                                          "systemd-networkd.service",
                                                          "networking.service",
                                                          "network.service"};
constexpr std::array<std::string_view, 2U> kCautionPrefixes{"getty@", "serial-getty@"};

[[nodiscard]] bool starts_with(const std::string_view text, const std::string_view prefix) noexcept {
    return (text.size() >= prefix.size()) && (text.substr(0U, prefix.size()) == prefix);
}

[[nodiscard]] bool ends_with(const std::string_view text, const std::string_view suffix) noexcept {
    return (text.size() >= suffix.size()) && (text.substr(text.size() - suffix.size()) == suffix);
}

[[nodiscard]] bool is_digit(const char c) noexcept {
    return (c >= '0') && (c <= '9');
}

[[nodiscard]] bool is_letter(const char c) noexcept {
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z'));
}

[[nodiscard]] std::vector<std::string_view> components_of(const std::string_view path) {
    std::vector<std::string_view> parts{};
    std::size_t start{0U};
    for (std::size_t round{0U}; (start <= path.size()) && (round < kMaxComponents); ++round) {
        std::size_t end{path.find('/', start)};
        if (end == std::string_view::npos) {
            end = path.size();
        }
        if (end > start) {
            parts.push_back(path.substr(start, end - start));
        }
        start = end + 1U;
    }
    return parts;
}

/// @return -1, 0 or 1 as @p value is below, at or above 0.
[[nodiscard]] int sign_of(const int value) noexcept {
    if (value == 0) {
        return 0;
    }
    return (value < 0) ? -1 : 1;
}

/// @return the end of the run of digits of @p text that starts at @p begin.
[[nodiscard]] std::size_t digits_end(const std::string_view text, const std::size_t begin) noexcept {
    std::size_t end{begin};
    while ((end < text.size()) && is_digit(text[end])) {  // bounded by the text's size
        ++end;
    }
    return end;
}

/// Compares the numbers that start at @p i in @p a and @p j in @p b (leading zeros ignored), and moves both past
/// them. @return below 0, 0 or above 0.
[[nodiscard]] int compare_numbers(const std::string_view a, std::size_t& i, const std::string_view b,
                                  std::size_t& j) noexcept {
    const std::size_t end_a{digits_end(a, i)};
    const std::size_t end_b{digits_end(b, j)};
    std::string_view number_a{a.substr(i, end_a - i)};
    std::string_view number_b{b.substr(j, end_b - j)};
    number_a.remove_prefix(std::min(number_a.find_first_not_of('0'), number_a.size()));
    number_b.remove_prefix(std::min(number_b.find_first_not_of('0'), number_b.size()));
    i = end_a;
    j = end_b;
    if (number_a.size() != number_b.size()) {
        return (number_a.size() < number_b.size()) ? -1 : 1;
    }
    return sign_of(number_a.compare(number_b));
}

/// @return the number of "session-<n>.scope", or empty.
[[nodiscard]] std::string session_number(const std::string_view name) {
    constexpr std::string_view kPrefix{"session-"};
    constexpr std::string_view kSuffix{".scope"};
    if (!starts_with(name, kPrefix) || !ends_with(name, kSuffix) || (name.size() <= kPrefix.size() + kSuffix.size())) {
        return std::string{};
    }
    const std::string_view number{name.substr(kPrefix.size(), name.size() - kPrefix.size() - kSuffix.size())};
    return std::all_of(number.begin(), number.end(), is_digit) ? std::string{number} : std::string{};
}

[[nodiscard]] Place unit_place(const Kind kind, const std::string_view unit) {
    Place place{};
    if (is_unit_name(unit)) {
        place.kind = kind;
        place.unit = std::string{unit};
    }
    return place;
}

/// The place of the part of a path below user@<uid>.service.
[[nodiscard]] Place user_place(const std::vector<std::string_view>& parts, const std::size_t manager) {
    if ((manager + 1U >= parts.size()) || (parts[manager + 1U] == "init.scope")) {
        return unit_place(Kind::kUserManager, parts[manager]);
    }
    for (std::size_t index{manager + 1U}; index < parts.size(); ++index) {
        if (ends_with(parts[index], ".service")) {
            return unit_place(Kind::kUserService, parts[index]);
        }
    }
    // An application the desktop started in a scope of its own: a program to restart.
    return unit_place(Kind::kProgram, parts.back());
}

[[nodiscard]] bool caution_for(const std::string_view unit) noexcept {
    const bool listed{std::find(kCautionUnits.begin(), kCautionUnits.end(), unit) != kCautionUnits.end()};
    const bool prefixed{std::any_of(kCautionPrefixes.begin(), kCautionPrefixes.end(),
                                    [unit](const std::string_view prefix) { return starts_with(unit, prefix); })};
    return listed || prefixed;
}

[[nodiscard]] std::string command_for(const Kind kind, const std::string& unit) {
    std::string command{};
    if (kind == Kind::kSystemManager) {
        command = "systemctl daemon-reexec";
    } else if (kind == Kind::kSystemService) {
        command = "systemctl restart " + unit;
    } else if (kind == Kind::kUserManager) {
        command = "systemctl --user daemon-reexec";
    } else if (kind == Kind::kUserService) {
        command = "systemctl --user restart " + unit;
    } else {
        // A session, a container or a program: no one command restarts it.
    }
    return command;
}

[[nodiscard]] bool per_user(const Kind kind) noexcept {
    return (kind != Kind::kSystemManager) && (kind != Kind::kSystemService) && (kind != Kind::kContainer);
}

/// The key that groups processes into one restart and orders the restarts.
[[nodiscard]] std::string group_key(const Place& place, const ProcessFacts& process) {
    std::string key(1U, static_cast<char>('0' + static_cast<int>(place.kind)));
    if (place.kind == Kind::kSession) {
        // Sessions in number order: pad to a fixed width.
        key += std::string(std::max<std::size_t>(20U, place.session.size()) - place.session.size(), '0');
        key += place.session;
    } else {
        key += place.unit.empty() ? process.name : place.unit;
    }
    if (per_user(place.kind)) {
        key += '\x01';
        key += std::to_string(process.uid);
    }
    return key;
}

template <typename T>
void add_once(std::vector<T>& values, const T& value) {
    if (std::find(values.begin(), values.end(), value) == values.end()) {
        values.push_back(value);
    }
}

[[nodiscard]] bool exists(const platform::SystemRoots& roots, const std::string_view absolute) {
    const std::string path{roots.path(absolute)};
    return ::access(path.c_str(), F_OK) == 0;
}

[[nodiscard]] std::string_view trimmed(const std::string_view text) noexcept {
    const std::size_t first{text.find_first_not_of(" \t\r\n")};
    if (first == std::string_view::npos) {
        return std::string_view{};
    }
    const std::size_t last{text.find_last_not_of(" \t\r\n")};
    return text.substr(first, (last - first) + 1U);
}

/// @return the container the system runs in (systemd's name for it), or empty.
[[nodiscard]] std::string container_of(const platform::SystemRoots& roots) {
    const Expected<std::string> marker{core::read_small_file(roots.path("/run/systemd/container"), kMaxReleaseBytes)};
    std::string name{marker.has_value() ? std::string{trimmed(marker.value())} : std::string{}};
    if (name.empty() && exists(roots, "/.dockerenv")) {
        name = "docker";
    } else if (name.empty() && exists(roots, "/run/.containerenv")) {
        name = "podman";
    } else {
        // systemd's name, or none.
    }
    return name;
}

/// @return the names of the kernel module folders (one per installed kernel).
[[nodiscard]] std::vector<std::string> installed_kernels(const platform::SystemRoots& roots) {
    std::vector<std::string> kernels{};
    for (const std::string_view folder : {std::string_view{"/usr/lib/modules"}, std::string_view{"/lib/modules"}}) {
        std::vector<platform::FolderEntry> entries{};
        const takt::Status status{platform::list_folder(roots.path(folder), kMaxKernels, entries)};
        if (kernels.empty() && (takt::is_ok(status) || (status == takt::Status::kResourceLimit))) {
            for (const platform::FolderEntry& entry : entries) {
                if ((entry.kind == platform::EntryKind::kFolder) && !entry.name.empty() &&
                    is_digit(entry.name.front())) {
                    kernels.push_back(entry.name);
                }
            }
        }
    }
    return kernels;
}

[[nodiscard]] std::vector<std::string> flag_packages(const platform::SystemRoots& roots) {
    std::vector<std::string> packages{};
    const Expected<std::string> text{core::read_small_file(roots.path("/run/reboot-required.pkgs"), kMaxFlagBytes)};
    if (!text.has_value()) {
        return packages;
    }
    std::string_view rest{text.value()};
    for (std::size_t line_count{0U}; !rest.empty() && (line_count < kMaxFlagLines); ++line_count) {
        std::size_t end{rest.find('\n')};
        if (end == std::string_view::npos) {
            end = rest.size();
        }
        const std::string_view name{trimmed(rest.substr(0U, end))};
        rest.remove_prefix(std::min(end + 1U, rest.size()));
        if (!name.empty() && (packages.size() < kMaxFlagPackages)) {
            add_once(packages, std::string{name});
        }
    }
    return packages;
}

/// Reads one process. @return false when it runs no deleted system code (or is gone); @p denied when another
///         user's process could not be read.
[[nodiscard]] bool read_process(const platform::SystemRoots& roots, const std::int32_t pid, ProcessFacts& facts,
                                bool& denied) {
    denied = false;
    const Expected<std::vector<platform::DeletedMapping>> mapped{
        platform::read_deleted_mappings(roots, pid, kMaxMappedFiles)};
    if (!mapped.has_value()) {
        if (mapped.status() == takt::Status::kPermissionDenied) {
            // Kernel threads have no command line and no code to restart: only count real programs.
            const Expected<std::vector<std::string>> arguments{platform::read_cmdline(roots, pid)};
            denied = arguments.has_value() && !arguments.value().empty();
        }
        return false;
    }
    for (const platform::DeletedMapping& file : mapped.value()) {
        if (is_system_code(file)) {
            facts.files.push_back(file.path);
        }
    }
    if (facts.files.empty()) {
        return false;
    }
    const Expected<platform::ProcessStatus> status{platform::read_process_status(roots, pid)};
    if (!status.has_value()) {
        return false;  // gone meanwhile
    }
    facts.pid = pid;
    facts.uid = status.value().real_uid;
    facts.name = status.value().name;
    const Expected<std::string> cgroup{platform::read_unit_cgroup_path(roots, pid)};
    if (cgroup.has_value()) {
        facts.cgroup = cgroup.value();
    }
    return true;
}

}  // namespace

bool is_unit_name(const std::string_view name) noexcept {
    const bool suffixed{std::any_of(kUnitSuffixes.begin(), kUnitSuffixes.end(), [name](const std::string_view suffix) {
        return (name.size() > suffix.size()) && ends_with(name, suffix);
    })};
    const bool characters{std::all_of(name.begin(), name.end(), [](const char c) {
        return is_letter(c) || is_digit(c) || (std::string_view{":-_.\\@"}.find(c) != std::string_view::npos);
    })};
    return suffixed && characters && (name.size() <= kMaxUnitName) && (name.front() != '.');
}

Place place_of(const std::string_view cgroup_path) {
    const std::vector<std::string_view> parts{components_of(cgroup_path)};
    Place place{};
    if (parts.empty()) {
        return place;
    }
    if ((parts.size() == 1U) && (parts.front() == "init.scope")) {
        return unit_place(Kind::kSystemManager, parts.front());
    }
    for (std::size_t index{0U}; index < parts.size(); ++index) {
        const std::string_view part{parts[index]};
        if (starts_with(part, "user@") && ends_with(part, ".service")) {
            return user_place(parts, index);
        }
        const std::string session{session_number(part)};
        if (!session.empty()) {
            place.kind = Kind::kSession;
            place.unit = std::string{part};
            place.session = session;
            return place;
        }
        if (ends_with(part, ".service")) {
            return unit_place(Kind::kSystemService, part);
        }
        if (ends_with(part, ".scope") &&
            std::any_of(kContainerScopes.begin(), kContainerScopes.end(),
                        [part](const std::string_view prefix) { return starts_with(part, prefix); })) {
            return unit_place(Kind::kContainer, part);
        }
    }
    if (ends_with(parts.back(), ".scope")) {
        place = unit_place(Kind::kProgram, parts.back());
    }
    return place;
}

bool is_system_code(const platform::DeletedMapping& file) {
    const std::string_view path{file.path};
    const bool system{std::any_of(kSystemFolders.begin(), kSystemFolders.end(),
                                  [path](const std::string_view folder) { return starts_with(path, folder); })};
    const std::size_t slash{path.rfind('/')};
    const std::string_view name{path.substr((slash == std::string_view::npos) ? 0U : (slash + 1U))};
    const bool library{ends_with(name, ".so") || (name.find(".so.") != std::string_view::npos)};
    return system && (file.executable || library);
}

std::vector<Restart> group_restarts(const std::vector<ProcessFacts>& processes,
                                    const std::map<std::uint32_t, std::string>& users) {
    std::map<std::string, Restart> grouped{};
    for (const ProcessFacts& process : processes) {
        const Place place{place_of(process.cgroup)};
        Restart& restart{grouped[group_key(place, process)]};
        if (restart.pids.empty()) {
            restart.kind = place.kind;
            restart.unit = place.unit;
            restart.session = place.session;
            restart.uid = process.uid;
            const auto user{users.find(process.uid)};
            restart.user = (user != users.end()) ? user->second : std::to_string(process.uid);
            restart.command = command_for(place.kind, place.unit);
            restart.caution = (place.kind == Kind::kSystemService) && caution_for(place.unit);
        }
        restart.pids.push_back(process.pid);
        add_once(restart.names, process.name);
        for (const std::string& file : process.files) {
            if (std::find(restart.files.begin(), restart.files.end(), file) != restart.files.end()) {
                continue;
            }
            if (restart.files.size() < kMaxFilesShown) {
                restart.files.push_back(file);
            } else {
                ++restart.more_files;  // counted once per process that has it: an estimate past the list
            }
        }
    }
    std::vector<Restart> restarts{};
    restarts.reserve(grouped.size());
    for (auto& entry : grouped) {
        restarts.push_back(std::move(entry.second));
    }
    return restarts;
}

int compare_versions(const std::string_view a, const std::string_view b) noexcept {
    std::size_t i{0U};
    std::size_t j{0U};
    for (std::size_t step{0U}; (step < kMaxVersionSteps) && (i < a.size()) && (j < b.size()); ++step) {
        int order{0};
        if (is_digit(a[i]) && is_digit(b[j])) {
            order = compare_numbers(a, i, b, j);
        } else {
            order = sign_of(static_cast<int>(static_cast<unsigned char>(a[i])) -
                            static_cast<int>(static_cast<unsigned char>(b[j])));
            ++i;
            ++j;
        }
        if (order != 0) {
            return order;
        }
    }
    if ((i < a.size()) == (j < b.size())) {
        return 0;
    }
    return (i < a.size()) ? 1 : -1;
}

std::string kernel_flavour(const std::string_view release) {
    const std::size_t dash{release.rfind('-')};
    if (dash == std::string_view::npos) {
        return std::string{};
    }
    const std::string_view last{release.substr(dash + 1U)};
    const bool letter{std::any_of(last.begin(), last.end(), is_letter)};
    return (letter && (last.find('.') == std::string_view::npos)) ? std::string{last} : std::string{};
}

RebootCheck decide_reboot(std::string running, const std::vector<std::string>& installed, std::string container,
                          const bool flagged, std::vector<std::string> flagged_by) {
    RebootCheck check{};
    check.running = std::move(running);
    check.container = std::move(container);
    check.flagged = flagged;
    check.flagged_by = std::move(flagged_by);
    check.kernel_checked = check.container.empty() && !check.running.empty() && !installed.empty();
    if (!check.kernel_checked) {
        return check;
    }
    const std::string flavour{kernel_flavour(check.running)};
    for (const std::string& kernel : installed) {
        if ((kernel_flavour(kernel) == flavour) &&
            (check.newest.empty() || (compare_versions(kernel, check.newest) > 0))) {
            check.newest = kernel;
        }
    }
    check.newer_kernel = !check.newest.empty() && (compare_versions(check.newest, check.running) > 0);
    check.running_removed = std::find(installed.begin(), installed.end(), check.running) == installed.end();
    return check;
}

Counts count(const Report& report) noexcept {
    Counts counts{};
    for (const Restart& restart : report.restarts) {
        if ((restart.kind == Kind::kSystemManager) || (restart.kind == Kind::kSystemService)) {
            ++counts.services;
        } else if ((restart.kind == Kind::kUserManager) || (restart.kind == Kind::kUserService)) {
            ++counts.user_services;
        } else if (restart.kind == Kind::kSession) {
            ++counts.sessions;
        } else {
            ++counts.programs;
        }
    }
    return counts;
}

Report check(const platform::SystemRoots& roots, const bool root, const std::int32_t self_pid) {
    Report report{};
    report.root = root;
    std::vector<ProcessFacts> found{};
    const Expected<std::vector<std::int32_t>> pids{platform::list_processes(roots)};
    if (pids.has_value()) {
        for (const std::int32_t pid : pids.value()) {
            if (pid == self_pid) {
                continue;
            }
            ProcessFacts facts{};
            bool denied{false};
            if (read_process(roots, pid, facts, denied)) {
                found.push_back(std::move(facts));
            }
            if (denied) {
                ++report.unreadable;
            } else {
                ++report.processes;
            }
        }
    }
    std::map<std::uint32_t, std::string> users{};
    const Expected<std::vector<platform::Account>> accounts{platform::read_accounts(roots)};
    if (accounts.has_value()) {
        for (const platform::Account& account : accounts.value()) {
            static_cast<void>(users.emplace(account.uid, account.name));
        }
    }
    report.restarts = group_restarts(found, users);

    const Expected<std::string> release{
        platform::read_kernel_text(roots.path("/proc/sys/kernel/osrelease"), kMaxReleaseBytes)};
    report.reboot = decide_reboot(release.has_value() ? std::string{trimmed(release.value())} : std::string{},
                                  installed_kernels(roots), container_of(roots), exists(roots, "/run/reboot-required"),
                                  flag_packages(roots));
    return report;
}

}  // namespace house::restart
