/// @file rules.hpp
/// @brief The process check's findings (docs/FEATURES.md, 7), as pure functions over a Sample: DiskCleaner's rule
///        set translated to Linux, plus LD_PRELOAD and attached tracers.
///
/// A finding is worth a look, not proof: the texts say what was seen and why it can be harmless. Package ownership
/// is asked through a function, so tests decide it.

#ifndef HOUSE_FEATURES_PROCESSES_RULES_HPP
#define HOUSE_FEATURES_PROCESSES_RULES_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "features/processes/packages.hpp"
#include "features/processes/sample.hpp"

namespace house::processes {

enum class Severity : std::uint8_t {
    kNote,        ///< good to know
    kWarning,     ///< uses a lot, or is stuck
    kSuspicious,  ///< looks like something hiding: worth a look, not proof
};

enum class FindingKind : std::uint8_t {
    kHighCpu,
    kHighMemory,
    kManyDescriptors,
    kNearLimits,
    kManyThreads,
    kStopped,
    kStuck,
    kLeftover,
    kZombies,
    kManyCopies,
    kHighDiskIo,
    kHighNetwork,
    kManyConnections,
    kNameImpostor,
    kDisguisedName,
    kRunsFromTrash,
    kNotPackaged,
    kRunsFromDownloads,
    kDeletedExecutable,
    kListensNotPackaged,
    kLdPreload,
    kTraced,
};

struct Finding final {
    FindingKind kind{FindingKind::kHighCpu};
    Severity severity{Severity::kNote};
    std::vector<std::int32_t> pids;  ///< the processes it is about, the first the main one
    std::string name;                ///< the program's name
    std::string title;               ///< one line: "Uses 1.8 cores"
    std::string detail;              ///< what was seen, and why it can be harmless
};

struct Thresholds final {
    double machine_share{0.5};                ///< HighCpu: of the whole machine
    double one_core{0.9};                     ///< HighCpu: one core spinning, on a machine of several
    std::uint64_t memory_bytes{1073741824U};  ///< HighMemory: at least this...
    double memory_share{0.2};                 ///< ...and this share of RAM
    std::uint64_t descriptors{10000U};        ///< many open descriptors...
    double descriptor_share{0.8};             ///< ...or this share of its limit
    double limit_share{0.9};                  ///< near its cgroup's pids.max or memory.max
    std::uint32_t threads{1000U};
    std::uint64_t disk_per_second{52428800U};     ///< 50 MiB/s read and written
    std::uint64_t network_per_second{10485760U};  ///< 10 MiB/s
    std::uint32_t connections{500U};
    std::size_t copies{50U};  ///< of one program, for one user
    double idle_core{0.01};   ///< a leftover is this idle
};

struct RuleContext final {
    std::uint32_t uid{0};  ///< who runs the check
    bool root{false};
    std::int32_t self_pid{0};  ///< the check itself is never a finding
    /// Package ownership of an executable; kUnknown when empty (the not-packaged findings are then not made).
    std::function<Ownership(const std::string& path)> owner;
};

/// @return the findings, most severe first, then by kind, then by pid.
[[nodiscard]] std::vector<Finding> check(const Sample& sample, const RuleContext& context,
                                         const Thresholds& thresholds);

[[nodiscard]] std::string_view kind_name(FindingKind kind) noexcept;       ///< "high-cpu", for JSON
[[nodiscard]] std::string_view severity_name(Severity severity) noexcept;  ///< "note", "warning", "suspicious"

/// Helpers the rules use, public for their tests.
[[nodiscard]] bool is_system_path(std::string_view path) noexcept;  ///< /usr, /bin, /sbin, /lib*, /opt, /snap
[[nodiscard]] bool one_letter_away(std::string_view left, std::string_view right) noexcept;
/// A file name made to look like a document: "invoice.pdf", a right-to-left override, trailing spaces.
[[nodiscard]] bool looks_disguised(std::string_view file_name) noexcept;

}  // namespace house::processes

#endif  // HOUSE_FEATURES_PROCESSES_RULES_HPP
