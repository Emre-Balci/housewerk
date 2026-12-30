/// @file delete_action.hpp
/// @brief The actions "delete" (each match of the item's paths, and everything inside) and "delete-contents" (what is
///        inside each matched folder, keeping the folder).

#ifndef HOUSE_CORE_HANDLERS_DELETE_ACTION_HPP
#define HOUSE_CORE_HANDLERS_DELETE_ACTION_HPP

#include <string_view>

#include "core/registry/handlers.hpp"

namespace house::core {

class DeleteAction final : public ActionHandler {
public:
    /// @p contents: delete-contents, otherwise delete.
    explicit DeleteAction(bool contents) noexcept : contents_{contents} {}

    [[nodiscard]] std::string_view id() const noexcept override;
    /// At least one path, each absolute or starting with `~` or a variable. Optional parameters: `skip` (name patterns
    /// of matches to leave out: a service's private folder in /tmp), `keep-special` ("true": leave sockets, FIFOs and
    /// devices inside the roots) and `owner-only` ("true", user-scoped items only: only matches the owner owns, in a
    /// folder shared by everyone).
    [[nodiscard]] takt::Status validate(const Item& item) const override;
    /// One root per match, measured (with the item's age limit) for the plan's estimate.
    [[nodiscard]] Expected<ItemPlan> plan(const Item& item, const EngineContext& context) const override;

private:
    bool contents_;
};

}  // namespace house::core

#endif  // HOUSE_CORE_HANDLERS_DELETE_ACTION_HPP
