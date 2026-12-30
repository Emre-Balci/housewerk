// `housewerk memory [--top=N] [--json]` and `housewerk free-memory [--reclaim] [--drop-caches] [--slab] [--compact]
// [--json]` (docs/FEATURES.md, 6).

#include "features/memory/memory_cli.hpp"
#include "core/text.hpp"

#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

#include "features/memory/memory.hpp"
#include "features/memory/memory_format.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kDefaultTop{10U};
[[nodiscard]] std::string_view free_usage() noexcept {
    return tr("[--reclaim] [--drop-caches] [--slab] [--compact] [--json]");
}

[[nodiscard]] takt::Status run_memory(const CliContext& context, const takt::CommandArguments& arguments,
                                      const takt::CommandOutput& out) {
    const takt::Result<std::size_t> top{arguments.unsigned_option<std::size_t>("top", kDefaultTop)};
    const bool json{arguments.has_flag("json")};
    const std::size_t known{(arguments.option("top").has_value() ? 1U : 0U) + (json ? 1U : 0U)};
    if (!top.has_value() || (top.value() > memory::kMaxTop) || (known != arguments.tokens().size())) {
        context.error(fill(tr("error: memory takes [--top=0..{0}] [--json]"), {std::to_string(memory::kMaxTop)}));
        return takt::Status::kInvalidArgument;
    }
    memory::StatusOptions options{};
    options.top = top.value();
    const memory::MemoryStatus status{memory::read_status(platform::SystemRoots{}, options)};
    out.line(json ? memory::render_status_json(status) : memory::render_status_text(status));
    return status.has_info ? takt::Status::kOk : takt::Status::kSystemError;
}

[[nodiscard]] takt::Status run_free_memory(CliContext& context, const takt::CommandArguments& arguments,
                                           const takt::CommandOutput& out) {
    const memory::FreeContext free_context{
        memory::detect_context(platform::SystemRoots{}, ::getuid(), ::geteuid() == 0U)};
    const std::vector<memory::ActionInfo> infos{memory::list_actions(free_context)};
    std::vector<memory::FreeAction> actions{};
    std::size_t known{0U};
    for (const memory::ActionInfo& info : infos) {
        if (arguments.has_flag(info.name)) {
            actions.push_back(info.action);
            ++known;
        }
    }
    const bool json{arguments.has_flag("json")};
    known += json ? 1U : 0U;
    if (known != arguments.tokens().size()) {
        context.error(fill(tr("error: free-memory takes {0}"), {free_usage()}));
        return takt::Status::kInvalidArgument;
    }
    // Dropping caches and compacting were asked for, and only root may: offer to run it again as root.
    const bool root_only_asked{std::any_of(infos.begin(), infos.end(), [&arguments](const memory::ActionInfo& info) {
        return arguments.has_flag(info.name) && !info.available && (info.action != memory::FreeAction::kReclaim);
    })};
    if (root_only_asked && !json && (::geteuid() != 0U)) {
        context.want_root(std::string{tr("Dropping caches and compacting memory need root.")});
    }
    if (actions.empty()) {
        // No choice: what is ticked by default and possible here. The cache drops never are.
        for (const memory::ActionInfo& info : infos) {
            if (info.ticked_by_default && info.available) {
                actions.push_back(info.action);
            }
        }
    }
    if (actions.empty()) {
        context.error(fill(tr("free-memory: nothing can be freed this way here: reclaim {0}. As root, --drop-caches, "
                              "--slab and --compact are possible."),
                           {infos.front().why_not}));
        context.set_outcome(ExitCode::kPartial);
        return takt::Status::kNotSupported;
    }
    const memory::FreeResult result{memory::free_up(platform::SystemRoots{}, free_context, actions, {})};
    out.line(json ? memory::render_free_json(result) : memory::render_free_text(result));
    if (!result.all_ok()) {
        context.set_outcome(ExitCode::kPartial);
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_memory_commands(CliContext& context) noexcept {
    takt::Status status{context.commands.add(
        "memory", tr("Shows how memory is used: available, cache, swap, pressure, the biggest processes"),
        tr("[--top=N] [--json]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_memory(context, arguments, out);
        })};
    if (takt::is_ok(status)) {
        status = context.commands.add(
            "free-memory", tr("Gives memory back: reclaims idle memory; as root, drops caches or compacts"),
            free_usage(), [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
                return run_free_memory(context, arguments, out);
            });
    }
    return status;
}

}  // namespace house::cli
