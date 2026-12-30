#include "features/memory/memory.hpp"

#include <unistd.h>

#include <algorithm>
#include <array>

#include "core/format.hpp"
#include "core/text.hpp"

namespace house::memory {

using core::fill;
using core::tr;

namespace {

/// PSI averages are hundredths of a percent: 0.1 %, 5 % and 20 % of the last 10 seconds.
constexpr std::uint32_t kPressureLight{10U};
constexpr std::uint32_t kPressureModerate{500U};
constexpr std::uint32_t kPressureHeavy{2000U};
constexpr std::string_view kDropCaches{"/proc/sys/vm/drop_caches"};
constexpr std::string_view kCompactMemory{"/proc/sys/vm/compact_memory"};

[[nodiscard]] std::string reclaim_file(const std::string& cgroup) {
    std::string path{"/sys/fs/cgroup"};
    if (cgroup != "/") {
        path += cgroup;
    }
    path += "/memory.reclaim";
    return path;
}

[[nodiscard]] std::uint64_t stat_value(const std::vector<std::pair<std::string, std::uint64_t>>& stat,
                                       const std::string_view key) noexcept {
    const auto found{std::find_if(stat.begin(), stat.end(), [key](const std::pair<std::string, std::uint64_t>& entry) {
        return entry.first == key;
    })};
    return (found != stat.end()) ? found->second : 0U;
}

[[nodiscard]] ActionResult run_reclaim(const platform::SystemRoots& roots, const FreeContext& context,
                                       const bool has_swap) {
    ActionResult result{};
    result.action = FreeAction::kReclaim;
    const auto stat{platform::read_cgroup_memory_stat(roots, context.reclaim_cgroup)};
    if (!stat.has_value()) {
        result.status = stat.status();
        result.message = fill(tr("the memory use of {0} could not be read"), {context.reclaim_cgroup});
        return result;
    }
    // System-wide, idle program memory is left alone: swapping out every process at once is worse than the cure.
    const std::uint64_t amount{reclaim_amount(stat.value(), has_swap && !context.root)};
    if (amount == 0U) {
        result.message = fill(tr("Nothing to reclaim: no idle cache in {0}."), {context.reclaim_cgroup});
        return result;
    }
    const takt::Status status{
        platform::write_kernel_control(roots, reclaim_file(context.reclaim_cgroup), std::to_string(amount))};
    if (status == takt::Status::kResourceLimit) {
        // memory.reclaim answers EAGAIN when it gave back less than asked: what it did give back is still free.
        result.message =
            fill(tr("Reclaimed part of the {0} asked for; the rest is in use."), {core::format_bytes(amount)});
    } else if (takt::is_ok(status)) {
        result.message =
            fill(tr("Asked the kernel to reclaim {0} in {1}."), {core::format_bytes(amount), context.reclaim_cgroup});
    } else {
        result.status = status;
        result.message = fill(tr("memory.reclaim of {0} could not be written"), {context.reclaim_cgroup});
    }
    return result;
}

[[nodiscard]] ActionResult run_control(const platform::SystemRoots& roots, const FreeAction action,
                                       const std::string_view file, const std::string_view value,
                                       const std::string_view done) {
    ActionResult result{};
    result.action = action;
    result.status = platform::write_kernel_control(roots, file, value);
    result.message = takt::is_ok(result.status) ? std::string{done} : fill(tr("{0} could not be written"), {file});
    return result;
}

[[nodiscard]] bool action_available(const FreeContext& context, const FreeAction action) noexcept {
    bool available{false};
    switch (action) {
        case FreeAction::kReclaim:
            available = context.can_reclaim;
            break;
        case FreeAction::kDropPageCache:
        case FreeAction::kDropSlab:
            available = context.can_drop_caches;
            break;
        case FreeAction::kCompact:
            available = context.can_compact;
            break;
        default:
            break;
    }
    return available;
}

}  // namespace

void keep_top(std::vector<ProcessMemory>& processes, const std::size_t count) {
    const auto bigger{[](const ProcessMemory& left, const ProcessMemory& right) noexcept {
        return (left.rss != right.rss) ? (left.rss > right.rss) : (left.pid < right.pid);
    }};
    const std::size_t kept{std::min(count, processes.size())};
    std::partial_sort(processes.begin(), processes.begin() + static_cast<std::ptrdiff_t>(kept), processes.end(),
                      bigger);
    processes.resize(kept);
}

std::uint64_t available_bytes(const platform::MemInfo& info) noexcept {
    if (info.has_available) {
        return info.available;
    }
    // Before Linux 3.14: free memory and the cache, the estimate tools used then.
    return info.free + info.buffers + info.cached;
}

std::uint64_t used_bytes(const platform::MemInfo& info) noexcept {
    const std::uint64_t available{available_bytes(info)};
    return (info.total > available) ? (info.total - available) : 0U;
}

std::string_view pressure_word(const platform::Pressure& pressure) noexcept {
    std::string_view word{"none"};
    if (pressure.some_avg10 >= kPressureHeavy) {
        word = "heavy";
    } else if (pressure.some_avg10 >= kPressureModerate) {
        word = "moderate";
    } else if (pressure.some_avg10 >= kPressureLight) {
        word = "light";
    } else {
        // Under 0.1 %: no task waited for memory to speak of.
    }
    return word;
}

MemoryStatus read_status(const platform::SystemRoots& roots, const StatusOptions& options) {
    MemoryStatus status{};
    const takt::Result<platform::MemInfo> info{platform::read_meminfo(roots)};
    status.has_info = info.has_value();
    if (status.has_info) {
        status.info = info.value();
    }
    const takt::Result<platform::Pressure> pressure{platform::read_pressure(roots, "memory")};
    status.has_pressure = pressure.has_value();
    if (status.has_pressure) {
        status.pressure = pressure.value();
    }
    status.zram = platform::read_zram_devices(roots);
    status.zswap = platform::read_zswap(roots);

    const Expected<std::vector<std::int32_t>> pids{platform::list_processes(roots)};
    if (pids.has_value()) {
        std::vector<ProcessMemory> processes{};
        processes.reserve(pids.value().size());
        for (const std::int32_t pid : pids.value()) {
            const Expected<platform::ProcessStatus> process{platform::read_process_status(roots, pid)};
            // Kernel threads have no memory of their own; a process that ended meanwhile is not there.
            if (process.has_value() && (process.value().vm_rss_bytes > 0U)) {
                ProcessMemory entry{};
                entry.pid = pid;
                entry.uid = process.value().real_uid;
                entry.name = process.value().name;
                entry.rss = process.value().vm_rss_bytes;
                entry.anon = process.value().rss_anon_bytes;
                entry.swap = process.value().vm_swap_bytes;
                processes.push_back(std::move(entry));
            }
        }
        status.processes = processes.size();
        keep_top(processes, std::min(options.top, kMaxTop));
        for (ProcessMemory& process : processes) {
            const takt::Result<std::uint64_t> pss{
                options.pss ? platform::read_process_pss(roots, process.pid)
                            : takt::Result<std::uint64_t>::failure(takt::Status::kNotSupported)};
            process.has_pss = pss.has_value();
            process.pss = pss.has_value() ? pss.value() : 0U;
        }
        status.top = std::move(processes);
    }
    return status;
}

FreeContext detect_context(const platform::SystemRoots& roots, const std::uint32_t uid, const bool root) {
    FreeContext context{};
    context.root = root;
    if (root) {
        context.reclaim_cgroup = "/";
    } else {
        const std::string user{std::to_string(uid)};
        context.reclaim_cgroup = "/user.slice/user-" + user + ".slice/user@" + user + ".service";
    }
    context.can_reclaim = platform::can_write_kernel_control(roots, reclaim_file(context.reclaim_cgroup));
    context.can_drop_caches = platform::can_write_kernel_control(roots, kDropCaches);
    context.can_compact = platform::can_write_kernel_control(roots, kCompactMemory);
    return context;
}

std::vector<ActionInfo> list_actions(const FreeContext& context) {
    std::vector<ActionInfo> actions{};
    actions.reserve(kFreeActionCount);

    ActionInfo reclaim{};
    reclaim.action = FreeAction::kReclaim;
    reclaim.name = action_name(FreeAction::kReclaim);
    reclaim.title = std::string{context.root ? tr("Reclaim idle file cache, system-wide")
                                             : tr("Reclaim your session's idle memory")};
    reclaim.what = std::string{
        context.root ? tr("Asks the kernel to drop the file cache it would give up first under pressure, in every "
                          "cgroup. Programs read those files again when they need them.")
                     : tr("Asks the kernel to give back the idle cache of your programs and, with swap, move their "
                          "idle memory to it. They read it back when they need it, a little slower.")};
    reclaim.available = context.can_reclaim;
    reclaim.why_not =
        std::string{tr("needs cgroup v2, Linux 5.19 or newer and, for your own session, memory.reclaim "
                       "delegated to it by systemd")};
    reclaim.ticked_by_default = true;
    actions.push_back(std::move(reclaim));

    ActionInfo page_cache{};
    page_cache.action = FreeAction::kDropPageCache;
    page_cache.name = action_name(FreeAction::kDropPageCache);
    page_cache.title = std::string{tr("Drop the file cache")};
    page_cache.what =
        std::string{tr("Writes unsaved data to disk, then drops every cached file. The cache fills again "
                       "as files are read, and those reads are slower until it does: free memory is "
                       "not faster memory.")};
    page_cache.available = context.can_drop_caches;
    page_cache.why_not = fill(tr("only root can do this: sudo housewerk free-memory --{0}"), {page_cache.name});
    actions.push_back(std::move(page_cache));

    ActionInfo slab{};
    slab.action = FreeAction::kDropSlab;
    slab.name = action_name(FreeAction::kDropSlab);
    slab.title = std::string{tr("Drop the folder and file name caches")};
    slab.what = std::string{
        tr("Drops the kernel's cached folder entries and inodes. Listing folders is slower until they fill again.")};
    slab.available = context.can_drop_caches;
    slab.why_not = fill(tr("only root can do this: sudo housewerk free-memory --{0}"), {slab.name});
    actions.push_back(std::move(slab));

    ActionInfo compact{};
    compact.action = FreeAction::kCompact;
    compact.name = action_name(FreeAction::kCompact);
    compact.title = std::string{tr("Compact free memory")};
    compact.what =
        std::string{tr("Moves pages so free memory forms large blocks, for huge pages. It frees nothing and "
                       "can take a few seconds.")};
    compact.available = context.can_compact;
    compact.why_not = fill(tr("only root can do this: sudo housewerk free-memory --{0}"), {compact.name});
    actions.push_back(std::move(compact));
    return actions;
}

std::string_view action_name(const FreeAction action) noexcept {
    std::string_view name{"reclaim"};
    switch (action) {
        case FreeAction::kReclaim:
            name = "reclaim";
            break;
        case FreeAction::kDropPageCache:
            name = "drop-caches";
            break;
        case FreeAction::kDropSlab:
            name = "slab";
            break;
        case FreeAction::kCompact:
            name = "compact";
            break;
        default:
            break;
    }
    return name;
}

bool action_from_name(const std::string_view name, FreeAction& action) noexcept {
    constexpr std::array<FreeAction, kFreeActionCount> kAll{FreeAction::kReclaim, FreeAction::kDropPageCache,
                                                            FreeAction::kDropSlab, FreeAction::kCompact};
    const auto* const found{std::find_if(kAll.begin(), kAll.end(), [name](const FreeAction candidate) noexcept {
        return action_name(candidate) == name;
    })};
    if (found == kAll.end()) {
        return false;
    }
    action = *found;
    return true;
}

std::uint64_t reclaim_amount(const std::vector<std::pair<std::string, std::uint64_t>>& stat,
                             const bool has_swap) noexcept {
    const std::uint64_t file{stat_value(stat, "inactive_file")};
    const std::uint64_t anon{has_swap ? stat_value(stat, "inactive_anon") : 0U};
    return file + anon;
}

bool FreeResult::all_ok() const noexcept {
    return std::all_of(actions.begin(), actions.end(),
                       [](const ActionResult& action) noexcept { return takt::is_ok(action.status); });
}

FreeResult free_up(const platform::SystemRoots& roots, const FreeContext& context,
                   const std::vector<FreeAction>& actions, const FreeHooks& hooks) {
    FreeResult result{};
    const takt::Result<platform::MemInfo> before{platform::read_meminfo(roots)};
    result.has_before = before.has_value();
    result.available_before = before.has_value() ? available_bytes(before.value()) : 0U;
    const bool has_swap{before.has_value() && (before.value().swap_free > 0U)};

    std::array<bool, kFreeActionCount> wanted{};
    for (const FreeAction action : actions) {
        wanted[static_cast<std::size_t>(action)] = true;
    }
    bool synced{false};
    const auto sync_once{[&synced, &hooks]() {
        if (!synced) {
            if (hooks.sync) {
                hooks.sync();
            } else {
                ::sync();
            }
            synced = true;
        }
    }};
    for (std::size_t index{0U}; index < kFreeActionCount; ++index) {
        if (!wanted[index]) {
            continue;
        }
        const auto action{static_cast<FreeAction>(index)};
        if (!action_available(context, action)) {
            ActionResult refused{};
            refused.action = action;
            refused.status = takt::Status::kPermissionDenied;
            const std::vector<ActionInfo> infos{list_actions(context)};
            refused.message = infos[index].why_not;
            result.actions.push_back(std::move(refused));
            continue;
        }
        switch (action) {
            case FreeAction::kReclaim:
                result.actions.push_back(run_reclaim(roots, context, has_swap));
                break;
            case FreeAction::kDropPageCache:
                sync_once();
                result.actions.push_back(run_control(roots, action, kDropCaches, "1",
                                                     tr("Wrote unsaved data to disk and dropped the file cache.")));
                break;
            case FreeAction::kDropSlab:
                sync_once();
                result.actions.push_back(
                    run_control(roots, action, kDropCaches, "2", tr("Dropped the folder and file name caches.")));
                break;
            case FreeAction::kCompact:
                result.actions.push_back(run_control(roots, action, kCompactMemory, "1", tr("Compacted free memory.")));
                break;
            default:
                break;
        }
    }
    const takt::Result<platform::MemInfo> after{platform::read_meminfo(roots)};
    result.available_after = after.has_value() ? available_bytes(after.value()) : 0U;
    return result;
}

}  // namespace house::memory
