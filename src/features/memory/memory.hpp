/// @file memory.hpp
/// @brief Memory status and freeing it up (docs/FEATURES.md, 6): /proc/meminfo, pressure (PSI), zram and zswap, the
///        processes that use the most; and the kernel's ways to give memory back: reclaim in a cgroup, dropping the
///        page cache and the slab caches, compaction.
///
/// What freeing does is honest about itself: reclaimed memory and dropped caches fill again as programs run and read
/// files, and the next reads after a cache drop are slower. Nothing here ends a process or deletes a file.

#ifndef HOUSE_FEATURES_MEMORY_MEMORY_HPP
#define HOUSE_FEATURES_MEMORY_MEMORY_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "platform/kernel_files.hpp"
#include "platform/proc.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"

namespace house::memory {

/// The most processes a status lists.
inline constexpr std::size_t kMaxTop{200U};

struct ProcessMemory final {
    std::int32_t pid{0};
    std::uint32_t uid{0};
    std::string name;
    std::uint64_t rss{0};   ///< resident
    std::uint64_t anon{0};  ///< resident and anonymous (no file behind it)
    std::uint64_t swap{0};  ///< swapped out
    std::uint64_t pss{0};   ///< resident, shared pages divided among their users
    bool has_pss{false};    ///< smaps_rollup was readable (own processes, or as root)
};

struct MemoryStatus final {
    bool has_info{false};
    platform::MemInfo info;
    bool has_pressure{false};  ///< the kernel has PSI and it is on
    platform::Pressure pressure;
    std::vector<platform::ZramDevice> zram;
    platform::ZswapState zswap;
    std::vector<ProcessMemory> top;  ///< the biggest by resident memory, biggest first
    std::size_t processes{0};        ///< how many processes were looked at
};

struct StatusOptions final {
    std::size_t top{10U};  ///< at most kMaxTop
    bool pss{true};        ///< read PSS for the processes listed (costs a read of smaps_rollup each)
};

[[nodiscard]] MemoryStatus read_status(const platform::SystemRoots& roots, const StatusOptions& options);

/// Keeps the @p count biggest of @p processes by resident memory (then pid), biggest first.
void keep_top(std::vector<ProcessMemory>& processes, std::size_t count);
/// @return the memory in use: total minus available (minus free, buffers and cache on a kernel without
///         MemAvailable).
[[nodiscard]] std::uint64_t used_bytes(const platform::MemInfo& info) noexcept;
/// @return the memory available to start programs without swapping (MemAvailable, or an estimate before 3.14).
[[nodiscard]] std::uint64_t available_bytes(const platform::MemInfo& info) noexcept;
/// @return "none", "light", "moderate" or "heavy" for the share of the last 10 seconds that some task waited for
///         memory.
[[nodiscard]] std::string_view pressure_word(const platform::Pressure& pressure) noexcept;

// --- Freeing up ---

enum class FreeAction : std::uint8_t {
    kReclaim,        ///< memory.reclaim in a cgroup: the kernel writes out and drops what it would under pressure
    kDropPageCache,  ///< sync, then drop_caches 1: clean file pages
    kDropSlab,       ///< sync, then drop_caches 2: dentries and inodes
    kCompact,        ///< compact_memory: defragments free memory for large pages
};

inline constexpr std::size_t kFreeActionCount{4U};

/// Where this process stands: what it may write.
struct FreeContext final {
    bool root{false};
    /// The cgroup reclaim works on: the user's own systemd service (`/user.slice/user-UID.slice/user@UID.service`)
    /// or, as root, the root cgroup "/". Empty when there is none (cgroup v1, no systemd).
    std::string reclaim_cgroup;
    bool can_reclaim{false};  ///< memory.reclaim of that cgroup exists and is writable (Linux 5.19, delegation)
    bool can_drop_caches{false};
    bool can_compact{false};
};

struct ActionInfo final {
    FreeAction action{FreeAction::kReclaim};
    std::string_view name;  ///< "reclaim", "drop-caches", "slab", "compact": the CLI's option names
    std::string title;      ///< "Reclaim your session's memory"
    std::string what;       ///< what it does and what comes back, honestly
    bool available{false};
    std::string why_not;            ///< when not available
    bool ticked_by_default{false};  ///< only reclaim: the cache drops are never ticked by default
};

/// @return the context of this process: its privileges and the files it may write. @p uid is the real user.
[[nodiscard]] FreeContext detect_context(const platform::SystemRoots& roots, std::uint32_t uid, bool root);
/// @return the four actions, in FreeAction order, with what is possible in @p context.
[[nodiscard]] std::vector<ActionInfo> list_actions(const FreeContext& context);
/// @return the action named @p name (as ActionInfo::name); false when there is none.
[[nodiscard]] bool action_from_name(std::string_view name, FreeAction& action) noexcept;
[[nodiscard]] std::string_view action_name(FreeAction action) noexcept;

/// How much reclaim asks for: the inactive file pages of the cgroup, and its inactive anonymous pages when there
/// is swap to put them in. @p stat is the cgroup's memory.stat.
[[nodiscard]] std::uint64_t reclaim_amount(const std::vector<std::pair<std::string, std::uint64_t>>& stat,
                                           bool has_swap) noexcept;

struct ActionResult final {
    FreeAction action{FreeAction::kReclaim};
    takt::Status status{takt::Status::kOk};
    std::string message;  ///< what happened, in a sentence
};

struct FreeResult final {
    bool has_before{false};
    std::uint64_t available_before{0};
    std::uint64_t available_after{0};
    std::vector<ActionResult> actions;
    [[nodiscard]] bool all_ok() const noexcept;
};

/// What free_up calls that tests replace.
struct FreeHooks final {
    std::function<void()> sync;  ///< flushes dirty pages before a cache drop; ::sync() when empty
};

/// Runs @p actions in FreeAction order (each at most once). Actions not available in @p context fail with
/// kPermissionDenied without being tried. Reads the available memory before and after.
[[nodiscard]] FreeResult free_up(const platform::SystemRoots& roots, const FreeContext& context,
                                 const std::vector<FreeAction>& actions, const FreeHooks& hooks);

}  // namespace house::memory

#endif  // HOUSE_FEATURES_MEMORY_MEMORY_HPP
