/// @file run_action.hpp
/// @brief The action "run": one fixed program, written in the item (`journalctl --vacuum-time=2weeks`).
///
/// Parameters: `command` (the program and its arguments; the program is an absolute path, or a name found in the
/// system folders of platform::kSafePath when planning), optional `description`, `timeout` (seconds, default 600)
/// and `interruptible` ("false" for steps that must not be cut short). The plan shows the full command line.

#ifndef HOUSE_CORE_HANDLERS_RUN_ACTION_HPP
#define HOUSE_CORE_HANDLERS_RUN_ACTION_HPP

#include <string_view>

#include "core/registry/handlers.hpp"

namespace house::core {

class RunAction final : public ActionHandler {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "run";
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override;
    /// kNotFound when the program is not installed here (the item has nothing to do).
    [[nodiscard]] Expected<ItemPlan> plan(const Item& item, const EngineContext& context) const override;
};

/// Reads "timeout" (whole seconds, 1 to 86400) and "interruptible" ("true"/"false") of @p parameters into @p command,
/// with their defaults when absent. @return false when one is present but not valid.
[[nodiscard]] bool read_command_options(const Parameters& parameters, PlannedCommand& command);

}  // namespace house::core

#endif  // HOUSE_CORE_HANDLERS_RUN_ACTION_HPP
