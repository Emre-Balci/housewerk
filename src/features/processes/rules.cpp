#include "features/processes/rules.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

#include "core/format.hpp"
#include "core/text.hpp"

namespace house::processes {

using core::fill;
using core::tr;

namespace {

constexpr std::uint64_t kNoLimit{std::numeric_limits<std::uint64_t>::max()};
/// A small descriptor limit is not a leak: at least this many open before the share counts.
constexpr std::uint64_t kMinDescriptors{64U};
constexpr std::size_t kManyZombies{20U};
constexpr double kPercent{100.0};
constexpr double kTenths{10.0};

constexpr std::array<std::string_view, 10U> kDaemons{
    "sshd",           "systemd",        "cron",    "crond",   "dbus-daemon", "systemd-journal",
    "systemd-logind", "NetworkManager", "polkitd", "rsyslogd"};
constexpr std::array<std::string_view, 14U> kHelpers{
    "node",     "java",      "dotnet",          "ruby",     "deno",
    "bun",      "gopls",     "clangd",          "pyright",  "rust-analyzer",
    "tsserver", "ssh-agent", "language_server", "omnisharp"};
/// Hidden folders of a home where tools install their own programs: not worth a finding.
constexpr std::array<std::string_view, 18U> kToolFolders{
    ".vscode", ".vscode-server", ".cursor-server", ".cargo", ".rustup", ".nvm",    ".npm",    ".bun",    ".deno",
    ".sdkman", ".pyenv",         ".local",         ".steam", ".var",    ".dotnet", ".claude", ".gradle", ".m2"};
constexpr std::array<std::string_view, 19U> kDocumentExtensions{
    ".pdf", ".doc", ".docx", ".xls", ".xlsx", ".ppt", ".pptx", ".odt", ".jpg", ".jpeg",
    ".png", ".gif", ".txt",  ".mp3", ".mp4",  ".avi", ".zip",  ".rar", ".csv"};

[[nodiscard]] bool starts_with(const std::string_view text, const std::string_view prefix) noexcept {
    return (text.size() >= prefix.size()) && (text.substr(0U, prefix.size()) == prefix);
}

[[nodiscard]] bool contains(const std::string_view text, const std::string_view part) noexcept {
    return text.find(part) != std::string_view::npos;
}

[[nodiscard]] std::string percent(const double share) {
    return std::to_string(std::lround(share * kPercent)) + " %";
}

[[nodiscard]] std::string cores(const double value) {
    const long tenths{std::lround(value * kTenths)};
    return std::to_string(tenths / 10L) + "." + std::to_string(tenths % 10L);
}

[[nodiscard]] std::string_view file_name(const std::string_view path) noexcept {
    const std::size_t slash{path.rfind('/')};
    return (slash == std::string_view::npos) ? path : path.substr(slash + 1U);
}

[[nodiscard]] bool in_container(const std::string_view cgroup) noexcept {
    return contains(cgroup, "docker") || contains(cgroup, "libpod") || contains(cgroup, "containerd") ||
           contains(cgroup, "kubepods") || contains(cgroup, "/lxc") || contains(cgroup, "machine.slice");
}

/// The hidden folder of a home the path runs from ("/home/ann/.x/y": ".x"); empty when it is not one.
[[nodiscard]] std::string_view hidden_home_folder(const std::string_view path) noexcept {
    std::string_view rest{};
    if (starts_with(path, "/home/")) {
        rest = path.substr(6U);
        const std::size_t slash{rest.find('/')};
        rest = (slash == std::string_view::npos) ? std::string_view{} : rest.substr(slash + 1U);
    } else if (starts_with(path, "/root/")) {
        rest = path.substr(6U);
    } else {
        return std::string_view{};
    }
    const std::size_t slash{rest.find('/')};
    if (rest.empty() || (rest.front() != '.') || (slash == std::string_view::npos)) {
        return std::string_view{};
    }
    return rest.substr(0U, slash);
}

/// A process systemd started as a service (its own cgroup "x.service"), not something an app left behind.
[[nodiscard]] bool is_service(const std::string_view cgroup) noexcept {
    constexpr std::string_view kService{".service"};
    return (cgroup.size() >= kService.size()) && (cgroup.substr(cgroup.size() - kService.size()) == kService);
}

[[nodiscard]] bool is_helper(const std::string_view name) noexcept {
    return starts_with(name, "python") ||
           std::any_of(kHelpers.begin(), kHelpers.end(), [name](const std::string_view helper) noexcept {
               return (name == helper) || contains(name, "language-server") || contains(name, "languageserver");
           });
}

/// Collects findings and the facts several rules need.
class Checker final {
public:
    Checker(const Sample& sample, const RuleContext& context, const Thresholds& thresholds)
        : sample_{&sample}, context_{&context}, limits_{&thresholds} {
        for (const ProcessSample& process : sample_->processes) {
            by_pid_.emplace(process.facts.pid, &process);
        }
    }

    [[nodiscard]] std::vector<Finding> run() {
        for (const ProcessSample& process : sample_->processes) {
            if ((process.facts.pid == context_->self_pid) || process.facts.kernel_thread) {
                continue;
            }
            usage(process);
            state(process);
            traffic(process);
            identity(process);
        }
        zombies();
        copies();
        near_limits();
        std::sort(findings_.begin(), findings_.end(), [](const Finding& left, const Finding& right) noexcept {
            if (left.severity != right.severity) {
                return left.severity > right.severity;
            }
            if (left.kind != right.kind) {
                return left.kind < right.kind;
            }
            return left.pids.front() < right.pids.front();
        });
        return std::move(findings_);
    }

private:
    void add(const ProcessSample& process, const FindingKind kind, const Severity severity, std::string title,
             std::string detail) {
        Finding finding{};
        finding.kind = kind;
        finding.severity = severity;
        finding.pids.push_back(process.facts.pid);
        finding.name = process.facts.comm;
        finding.title = std::move(title);
        finding.detail = std::move(detail);
        findings_.push_back(std::move(finding));
    }

    [[nodiscard]] Ownership owner(const std::string& path) const {
        return context_->owner ? context_->owner(path) : Ownership::kUnknown;
    }

    [[nodiscard]] const ProcessSample* parent(const ProcessFacts& facts) const {
        const auto found{by_pid_.find(facts.ppid)};
        return (found != by_pid_.end()) ? found->second : nullptr;
    }

    void usage(const ProcessSample& process) {
        const ProcessFacts& facts{process.facts};
        if (process.whole_sample && (process.cpu_machine >= limits_->machine_share)) {
            add(process, FindingKind::kHighCpu, Severity::kWarning,
                fill(tr("Uses {0} of the machine's CPU"), {percent(process.cpu_machine)}),
                fill(tr("Over the whole sample ({0} cores). A build, a video call or a game does this too; a program "
                        "that should be idle does not."),
                     {cores(process.cpu_core)}));
        } else if (process.whole_sample && (sample_->cores > 1U) && (process.cpu_core >= limits_->one_core)) {
            add(process, FindingKind::kHighCpu, Severity::kNote, std::string{tr("Keeps one core busy")},
                fill(tr("It used {0} cores over the whole sample: busy work, or a loop that never waits."),
                     {cores(process.cpu_core)}));
        } else {
            // Not busy.
        }
        const std::uint64_t total{sample_->has_memory ? sample_->memory.total : 0U};
        if ((facts.rss >= limits_->memory_bytes) && (total > 0U) &&
            (static_cast<double>(facts.rss) >= (limits_->memory_share * static_cast<double>(total)))) {
            add(process, FindingKind::kHighMemory, Severity::kWarning,
                fill(tr("Uses {0} of memory"), {core::format_bytes(facts.rss)}),
                fill(tr("That is {0} of the machine's memory. Fine for a database or a virtual machine; a leak if it "
                        "keeps growing."),
                     {percent(static_cast<double>(facts.rss) / static_cast<double>(total))}));
        }
        const bool limited{facts.has_fd_limit && (facts.fd_limit != kNoLimit) && (facts.fd_limit > 0U)};
        if (facts.has_fds &&
            ((facts.fds >= limits_->descriptors) ||
             (limited && (facts.fds >= kMinDescriptors) &&
              (static_cast<double>(facts.fds) >= (limits_->descriptor_share * static_cast<double>(facts.fd_limit)))))) {
            add(process, FindingKind::kManyDescriptors, Severity::kWarning,
                fill(tr("{0} open files and sockets"), {std::to_string(facts.fds)}),
                limited ? fill(tr("Its limit is {0}: near it, opening one more fails. Many open descriptors often mean "
                                  "a leak."),
                               {std::to_string(facts.fd_limit)})
                        : std::string{tr("Many open descriptors often mean a leak.")});
        }
        if (facts.threads >= limits_->threads) {
            add(process, FindingKind::kManyThreads, Severity::kNote,
                fill(tr("{0} threads"), {std::to_string(facts.threads)}),
                std::string{
                    tr("Large servers and runtimes use many; a program that keeps starting threads leaks them.")});
        }
    }

    void state(const ProcessSample& process) {
        const ProcessFacts& facts{process.facts};
        if ((facts.state == 'T') || facts.frozen) {
            add(process, FindingKind::kStopped, Severity::kNote,
                std::string{facts.frozen ? tr("Frozen") : tr("Stopped")},
                std::string{
                    facts.frozen
                        ? tr("Its cgroup is frozen: it runs again when thawed.")
                        : tr("Stopped by a signal (Ctrl+Z in a terminal, or a debugger): it waits for SIGCONT.")});
        }
        if (process.stuck) {
            add(process, FindingKind::kStuck, Severity::kWarning, std::string{tr("Stuck waiting for the kernel")},
                std::string{tr("In uninterruptible sleep for the whole sample: usually slow or hung storage or a "
                               "network file system. It cannot be ended until the wait ends.")});
        }
        if (facts.tracer_pid != 0) {
            const auto tracer{by_pid_.find(facts.tracer_pid)};
            const std::string by{(tracer != by_pid_.end())
                                     ? tracer->second->facts.comm
                                     : fill(tr("process {0}"), {std::to_string(facts.tracer_pid)})};
            add(process, FindingKind::kTraced, Severity::kNote, fill(tr("Traced by {0}"), {by}),
                std::string{tr("A debugger or strace is attached: normal while you debug it.")});
        }
        if (facts.has_environ && facts.ld_preload && facts.has_exe && starts_with(facts.exe.path, "/snap/")) {
            // Ubuntu's snaps preload their own bindtextdomain.so: every snap does, it is not a sign of hiding.
            add(process, FindingKind::kLdPreload, Severity::kNote,
                std::string{tr("Loads a library before its own (LD_PRELOAD)")},
                std::string{tr("It is a snap, and snaps set this themselves to find their translations.")});
        } else if (facts.has_environ && facts.ld_preload) {
            add(process, FindingKind::kLdPreload, Severity::kWarning,
                std::string{tr("Loads a library before its own (LD_PRELOAD)")},
                std::string{tr("Some tools do this on purpose (overlays, sandboxes); malware does it to hide or to "
                               "listen in.")});
        }
        leftover(process);
    }

    void leftover(const ProcessSample& process) {
        const ProcessFacts& facts{process.facts};
        if (!process.whole_sample || (facts.tty_nr != 0) || !is_helper(facts.comm) ||
            (process.cpu_core >= limits_->idle_core) || (!context_->root && (facts.uid != context_->uid)) ||
            is_service(facts.cgroup)) {
            return;
        }
        const ProcessSample* const up{parent(facts)};
        const bool orphaned{(facts.ppid == 1) || ((up != nullptr) && (up->facts.comm == "systemd"))};
        if (orphaned) {
            add(process, FindingKind::kLeftover, Severity::kNote, std::string{tr("Idle helper left behind")},
                std::string{tr("Its parent ended and it has no terminal: often a language server or tool an editor "
                               "started and forgot. It is safe to end if nothing you use needs it.")});
        }
    }

    void traffic(const ProcessSample& process) {
        const std::uint64_t disk{process.read_per_second + process.write_per_second};
        if (disk >= limits_->disk_per_second) {
            add(process, FindingKind::kHighDiskIo, Severity::kNote,
                fill(tr("Reads and writes {0}/s"), {core::format_bytes(disk)}),
                std::string{tr("Copies, backups, indexing and updates do this for a while.")});
        }
        if (process.network_per_second >= limits_->network_per_second) {
            add(process, FindingKind::kHighNetwork, Severity::kNote,
                fill(tr("Moves {0}/s over TCP"), {core::format_bytes(process.network_per_second)}),
                std::string{tr("Downloads, updates, streaming and sync clients do this.")});
        }
        if (process.connections >= limits_->connections) {
            add(process, FindingKind::kManyConnections, Severity::kNote,
                fill(tr("{0} TCP connections"), {std::to_string(process.connections)}),
                std::string{tr("A busy server has many; a client with this many may be leaking them.")});
        }
    }

    void identity(const ProcessSample& process) {
        const ProcessFacts& facts{process.facts};
        if (!facts.has_exe) {
            return;
        }
        const std::string& path{facts.exe.path};
        impostor(process);
        if (looks_disguised(file_name(path))) {
            add(process, FindingKind::kDisguisedName, Severity::kSuspicious, std::string{tr("Disguised as a document")},
                fill(tr("The program file is named like a document or picture ({0}): a trick to get it opened."),
                     {file_name(path)}));
        }
        if (contains(path, "/.local/share/Trash/") || contains(path, "/.Trash-") || contains(path, "/.Trash/")) {
            add(process, FindingKind::kRunsFromTrash, Severity::kSuspicious, std::string{tr("Runs from the trash")},
                fill(tr("{0} was moved to the trash, yet runs."), {path}));
        }
        if (facts.exe.deleted) {
            deleted(process);
            return;
        }
        if (in_container(facts.cgroup)) {
            return;  // its files are the container's: the host's package database does not know them
        }
        packaging(process);
    }

    void impostor(const ProcessSample& process) {
        const ProcessFacts& facts{process.facts};
        const std::string& path{facts.exe.path};
        const bool bracketed{!facts.cmdline.empty() && !facts.cmdline.front().empty() &&
                             (facts.cmdline.front().front() == '[') && (facts.cmdline.front().back() == ']')};
        if (bracketed) {
            add(process, FindingKind::kNameImpostor, Severity::kSuspicious,
                std::string{tr("Named like a kernel thread")},
                fill(tr("It calls itself {0} but runs {1}: kernel threads have no program file."),
                     {facts.cmdline.front(), path}));
            return;
        }
        if (is_system_path(path) || in_container(facts.cgroup)) {
            return;
        }
        for (const std::string_view daemon : kDaemons) {
            const bool same{facts.comm == daemon};
            if (same || one_letter_away(facts.comm, daemon)) {
                add(process, FindingKind::kNameImpostor, Severity::kSuspicious,
                    same ? fill(tr("A system service's name from {0}"), {file_name(path)})
                         : fill(tr("Named one letter away from {0}"), {daemon}),
                    fill(tr("It runs {0}, outside the system's folders, where {1} never is."), {path, daemon}));
                return;
            }
        }
    }

    void deleted(const ProcessSample& process) {
        const std::string& path{process.facts.exe.path};
        if (starts_with(path, "/memfd:")) {
            add(process, FindingKind::kDeletedExecutable, Severity::kSuspicious,
                std::string{tr("Runs from memory only")},
                fill(tr("Its program was never a file ({0}): some runtimes do this, and so does malware that leaves "
                        "nothing on disk."),
                     {path}));
        } else if (is_system_path(path)) {
            add(process, FindingKind::kDeletedExecutable, Severity::kNote, std::string{tr("Updated while running")},
                fill(tr("{0} was replaced by an update: restart it to use the new version."), {path}));
        } else {
            add(process, FindingKind::kDeletedExecutable, Severity::kWarning,
                std::string{tr("Its program file was deleted")}, fill(tr("{0} is gone, yet it runs."), {path}));
        }
    }

    void packaging(const ProcessSample& process) {
        const std::string& path{process.facts.exe.path};
        if (starts_with(path, "/tmp/") || starts_with(path, "/dev/shm/") || starts_with(path, "/var/tmp/")) {
            add(process, FindingKind::kNotPackaged, Severity::kSuspicious,
                std::string{tr("Runs from a temporary folder")},
                fill(tr("{0} is in a folder anyone can write to, and no package installed it."), {path}));
            return;
        }
        const std::string_view hidden{hidden_home_folder(path)};
        const bool tool{std::find(kToolFolders.begin(), kToolFolders.end(), hidden) != kToolFolders.end()};
        if (!hidden.empty() && !tool && (owner(path) == Ownership::kNotPackaged)) {
            add(process, FindingKind::kNotPackaged, Severity::kWarning,
                std::string{tr("Runs from a hidden folder of a home")},
                fill(tr("{0} is not from a package. Programs installed per user live here too; malware hides here."),
                     {path}));
        } else if (contains(path, "/Downloads/")) {
            add(process, FindingKind::kRunsFromDownloads, Severity::kNote, std::string{tr("Runs from Downloads")},
                fill(tr("{0} runs where downloads land: fine for a program you just fetched."), {path}));
        } else {
            // Somewhere ordinary.
        }
        if (!process.listening_ports.empty() && !is_system_path(path) && (owner(path) == Ownership::kNotPackaged)) {
            std::string ports{};
            for (const std::uint16_t port : process.listening_ports) {
                ports += (ports.empty() ? "" : ", ") + std::to_string(port);
            }
            // A program in a tool's own folder (an editor's extension, a language server) listens for its editor.
            const bool by_tool{std::find(kToolFolders.begin(), kToolFolders.end(), hidden_home_folder(path)) !=
                               kToolFolders.end()};
            add(process, FindingKind::kListensNotPackaged, by_tool ? Severity::kNote : Severity::kWarning,
                fill(tr("Listens on port {0}"), {ports}),
                fill(by_tool ? tr("{0} is not from a package and waits for connections: a development server or a "
                                  "tool's helper (it lives in a tool's own folder), or a back door.")
                             : tr("{0} is not from a package and waits for connections: a development server, or a "
                                  "back door."),
                     {path}));
        }
    }

    void zombies() {
        std::map<std::int32_t, std::vector<const ProcessSample*>> by_parent{};
        for (const ProcessSample& process : sample_->processes) {
            if (process.facts.state == 'Z') {
                by_parent[process.facts.ppid].push_back(&process);
            }
        }
        for (const auto& [ppid, children] : by_parent) {
            Finding finding{};
            finding.kind = FindingKind::kZombies;
            finding.severity = (children.size() >= kManyZombies) ? Severity::kWarning : Severity::kNote;
            for (const ProcessSample* const child : children) {
                finding.pids.push_back(child->facts.pid);
            }
            finding.name = children.front()->facts.comm;
            const auto up{by_pid_.find(ppid)};
            const std::string parent_name{(up != by_pid_.end()) ? up->second->facts.comm : std::string{"?"}};
            finding.title = fill(tr("{0} ended processes not cleaned up by {1} ({2})"),
                                 {std::to_string(children.size()), parent_name, std::to_string(ppid)});
            finding.detail =
                std::string{tr("They hold no memory, only a slot each. The parent should collect them; "
                               "ending the parent clears them.")};
            findings_.push_back(std::move(finding));
        }
    }

    void copies() {
        std::map<std::pair<std::uint32_t, std::string>, std::vector<std::int32_t>> groups{};
        for (const ProcessSample& process : sample_->processes) {
            const ProcessFacts& facts{process.facts};
            if (!facts.kernel_thread && (facts.state != 'Z')) {
                groups[{facts.uid, facts.has_exe ? facts.exe.path : facts.comm}].push_back(facts.pid);
            }
        }
        for (const auto& [key, pids] : groups) {
            if (pids.size() < limits_->copies) {
                continue;
            }
            Finding finding{};
            finding.kind = FindingKind::kManyCopies;
            finding.severity = Severity::kNote;
            finding.pids = pids;
            finding.name = std::string{file_name(key.second)};
            finding.title = fill(tr("{0} copies running"), {std::to_string(pids.size())});
            finding.detail = std::string{tr("Browsers and editors run many; a script started in a loop does too.")};
            findings_.push_back(std::move(finding));
        }
    }

    void near_limits() {
        std::map<std::string, std::vector<const ProcessSample*>> cgroups{};
        for (const ProcessSample& process : sample_->processes) {
            if (!process.facts.cgroup.empty()) {
                cgroups[process.facts.cgroup].push_back(&process);
            }
        }
        for (const auto& [path, members] : cgroups) {
            const ProcessFacts& facts{members.front()->facts};
            const bool pids_near{near(facts.cgroup_pids, facts.cgroup_pids_max)};
            const bool memory_near{near(facts.cgroup_memory, facts.cgroup_memory_max)};
            if (!pids_near && !memory_near) {
                continue;
            }
            Finding finding{};
            finding.kind = FindingKind::kNearLimits;
            finding.severity = Severity::kWarning;
            for (const ProcessSample* const member : members) {
                finding.pids.push_back(member->facts.pid);
            }
            finding.name = facts.comm;
            finding.title =
                pids_near ? fill(tr("Near its limit of {0} tasks"), {std::to_string(facts.cgroup_pids_max)})
                          : fill(tr("Near its memory limit of {0}"), {core::format_bytes(facts.cgroup_memory_max)});
            finding.detail = fill(tr("{0}: at the limit, starting a thread or allocating memory fails, or the kernel "
                                     "ends a process in it."),
                                  {path});
            findings_.push_back(std::move(finding));
        }
    }

    [[nodiscard]] bool near(const std::uint64_t used, const std::uint64_t limit) const noexcept {
        return (limit != 0U) && (limit != kNoLimit) &&
               (static_cast<double>(used) >= (limits_->limit_share * static_cast<double>(limit)));
    }

    const Sample* sample_;
    const RuleContext* context_;
    const Thresholds* limits_;
    std::map<std::int32_t, const ProcessSample*> by_pid_;
    std::vector<Finding> findings_;
};

}  // namespace

bool is_system_path(const std::string_view path) noexcept {
    return starts_with(path, "/usr/") || starts_with(path, "/bin/") || starts_with(path, "/sbin/") ||
           starts_with(path, "/lib/") || starts_with(path, "/lib64/") || starts_with(path, "/opt/") ||
           starts_with(path, "/snap/");
}

bool one_letter_away(const std::string_view left, const std::string_view right) noexcept {
    if (left == right) {
        return false;
    }
    const std::string_view longer{(left.size() >= right.size()) ? left : right};
    const std::string_view shorter{(left.size() >= right.size()) ? right : left};
    if ((longer.size() - shorter.size()) > 1U) {
        return false;
    }
    std::size_t index{0U};
    while ((index < shorter.size()) && (longer[index] == shorter[index])) {
        ++index;
    }
    if (longer.size() == shorter.size()) {
        // One letter changed: the rest is equal.
        return longer.substr(index + 1U) == shorter.substr(std::min(index + 1U, shorter.size()));
    }
    // One letter added.
    return longer.substr(index + 1U) == shorter.substr(index);
}

bool looks_disguised(const std::string_view file_name) noexcept {
    // U+202E RIGHT-TO-LEFT OVERRIDE in UTF-8, spelled as bytes so no tool shows the source reordered.
    static constexpr std::array<char, 3U> kRightToLeftBytes{'\xE2', '\x80', '\xAE'};
    const std::string_view right_to_left{kRightToLeftBytes.data(), kRightToLeftBytes.size()};
    if (contains(file_name, right_to_left) || (!file_name.empty() && (file_name.back() == ' '))) {
        return true;
    }
    return std::any_of(
        kDocumentExtensions.begin(), kDocumentExtensions.end(), [file_name](const std::string_view extension) noexcept {
            if (file_name.size() <= extension.size()) {
                return false;
            }
            const std::string_view tail{file_name.substr(file_name.size() - extension.size())};
            return std::equal(
                tail.begin(), tail.end(), extension.begin(), [](const char left, const char right) noexcept {
                    const char lower{((left >= 'A') && (left <= 'Z')) ? static_cast<char>(left - 'A' + 'a') : left};
                    return lower == right;
                });
        });
}

std::vector<Finding> check(const Sample& sample, const RuleContext& context, const Thresholds& thresholds) {
    Checker checker{sample, context, thresholds};
    return checker.run();
}

std::string_view kind_name(const FindingKind kind) noexcept {
    constexpr std::array<std::string_view, 22U> kNames{"high-cpu",
                                                       "high-memory",
                                                       "many-descriptors",
                                                       "near-limits",
                                                       "many-threads",
                                                       "stopped",
                                                       "stuck",
                                                       "leftover",
                                                       "zombies",
                                                       "many-copies",
                                                       "high-disk-io",
                                                       "high-network",
                                                       "many-connections",
                                                       "name-impostor",
                                                       "disguised-name",
                                                       "runs-from-trash",
                                                       "not-packaged",
                                                       "runs-from-downloads",
                                                       "deleted-executable",
                                                       "listens-not-packaged",
                                                       "ld-preload",
                                                       "traced"};
    const auto index{static_cast<std::size_t>(kind)};
    return (index < kNames.size()) ? kNames[index] : std::string_view{"unknown"};
}

std::string_view severity_name(const Severity severity) noexcept {
    std::string_view name{"note"};
    if (severity == Severity::kWarning) {
        name = "warning";
    } else if (severity == Severity::kSuspicious) {
        name = "suspicious";
    } else {
        // A note.
    }
    return name;
}

}  // namespace house::processes
