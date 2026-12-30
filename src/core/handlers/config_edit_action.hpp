/// @file config_edit_action.hpp
/// @brief The action "config-edit": sets one setting in settings files people edit by hand (VS Code's
///        settings.json), such as a limit for a cache that would otherwise grow again.
///
/// Parameters: `files` (paths of the settings files, `~` and variables allowed; those that exist are edited), `key`
/// (the top-level setting), `value` (a whole number, true or false), and `when`: "missing" (only where the setting is
/// absent) or "missing-or-greater" (also where it is a larger number). The item's own paths are what its probe
/// measures (the cache the limit is for). The engine writes the edit, as the file's owner.

#ifndef HOUSE_CORE_HANDLERS_CONFIG_EDIT_ACTION_HPP
#define HOUSE_CORE_HANDLERS_CONFIG_EDIT_ACTION_HPP

#include <string_view>

#include "core/registry/handlers.hpp"

namespace house::core {

class ConfigEditAction final : public ActionHandler {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "config-edit";
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override;
    [[nodiscard]] Expected<ItemPlan> plan(const Item& item, const EngineContext& context) const override;
};

}  // namespace house::core

#endif  // HOUSE_CORE_HANDLERS_CONFIG_EDIT_ACTION_HPP
