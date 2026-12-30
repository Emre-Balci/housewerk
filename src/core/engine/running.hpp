/// @file running.hpp
/// @brief Which of some programs are running: the check behind Item::guard_process.

#ifndef HOUSE_CORE_ENGINE_RUNNING_HPP
#define HOUSE_CORE_ENGINE_RUNNING_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "platform/system_roots.hpp"

namespace house::core {

/// Whose processes count.
struct ProcessFilter final {
    bool any_user{true};
    std::uint32_t uid{0U};  ///< when !any_user: only processes of this real uid
};

/// @return the names of @p programs that have a running process (in the order of @p programs, each once). A process
///         matches a name when its short name (/proc/<pid>/stat, cut at 15 bytes) is the name or the name's first
///         15 bytes, or when the last component of its first command-line argument is the name. Processes that end
///         or cannot be read meanwhile are skipped.
[[nodiscard]] std::vector<std::string> running_programs(const platform::SystemRoots& roots,
                                                        const std::vector<std::string>& programs,
                                                        const ProcessFilter& filter);

/// @return the programs of @p item's guard_process that run now: any user's for a system item, the owner's for an
///         item of one account. Empty when the item has none or the context has no catalog.
[[nodiscard]] std::vector<std::string> guard_programs_running(const Item& item, const EngineContext& context);

}  // namespace house::core

#endif  // HOUSE_CORE_ENGINE_RUNNING_HPP
