#include "core/engine/running.hpp"

#include <cstddef>
#include <string_view>

#include "platform/expected.hpp"
#include "platform/proc.hpp"

namespace house::core {

namespace {

/// The kernel keeps this many bytes of a process's name.
constexpr std::size_t kCommBytes{15U};

[[nodiscard]] bool matches(const std::string& program, const std::string& comm, const std::string& argv0) {
    const std::string_view base{std::string_view{argv0}.substr(argv0.rfind('/') + 1U)};
    return (comm == program) || ((program.size() > kCommBytes) && (comm == program.substr(0U, kCommBytes))) ||
           (!argv0.empty() && (base == program));
}

/// Sets found[i] for each of @p programs the process @p pid matches (when @p filter accepts the process).
void mark_matches(const platform::SystemRoots& roots, const std::int32_t pid, const ProcessFilter& filter,
                  const std::vector<std::string>& programs, std::vector<bool>& found) {
    const Expected<platform::ProcessStat> stat{platform::read_process_stat(roots, pid)};
    if (!stat.has_value()) {
        return;
    }
    if (!filter.any_user) {
        const Expected<platform::ProcessStatus> status{platform::read_process_status(roots, pid)};
        if (!status.has_value() || (status.value().real_uid != filter.uid)) {
            return;
        }
    }
    const Expected<std::vector<std::string>> cmdline{platform::read_cmdline(roots, pid)};
    const std::string argv0{(cmdline.has_value() && !cmdline.value().empty()) ? cmdline.value().front()
                                                                              : std::string{}};
    for (std::size_t index{0U}; index < programs.size(); ++index) {
        if (!found[index] && matches(programs[index], stat.value().comm, argv0)) {
            found[index] = true;
        }
    }
}

}  // namespace

std::vector<std::string> running_programs(const platform::SystemRoots& roots, const std::vector<std::string>& programs,
                                          const ProcessFilter& filter) {
    std::vector<bool> found(programs.size(), false);
    if (!programs.empty()) {
        const Expected<std::vector<std::int32_t>> pids{platform::list_processes(roots)};
        const std::vector<std::int32_t> none{};
        for (const std::int32_t pid : pids.has_value() ? pids.value() : none) {
            mark_matches(roots, pid, filter, programs, found);
        }
    }
    std::vector<std::string> running{};
    for (std::size_t index{0U}; index < programs.size(); ++index) {
        if (found[index]) {
            running.push_back(programs[index]);
        }
    }
    return running;
}

std::vector<std::string> guard_programs_running(const Item& item, const EngineContext& context) {
    std::vector<std::string> running{};
    if (!item.guard_process.empty() && (context.catalog != nullptr)) {
        ProcessFilter filter{};
        filter.any_user = !item.has_owner;
        filter.uid = item.owner.uid;
        running = running_programs(context.catalog->roots, item.guard_process, filter);
    }
    return running;
}

}  // namespace house::core
