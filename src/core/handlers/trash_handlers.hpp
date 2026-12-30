/// @file trash_handlers.hpp
/// @brief The action "trash-empty" and the probe "trash": the freedesktop.org trashes of the item's owner, which are
///        the home trash ($XDG_DATA_HOME/Trash) and, on each local or temporary file system that is mounted, the
///        trash at the top of the mount ($topdir/.Trash/$uid or $topdir/.Trash-$uid), when it exists.

#ifndef HOUSE_CORE_HANDLERS_TRASH_HANDLERS_HPP
#define HOUSE_CORE_HANDLERS_TRASH_HANDLERS_HPP

#include <string>
#include <string_view>
#include <vector>

#include "core/registry/handlers.hpp"

namespace house::core {

/// @return the trash folders of @p item's owner that exist, each once: the home trash, then those of the walkable
///         mounts in the context.
[[nodiscard]] std::vector<std::string> find_trashes(const Item& item, const EngineContext& context);

/// Empties the trashes: what is inside files/ and info/ of each (the folders stay), and its directorysizes file.
class TrashEmptyAction final : public ActionHandler {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "trash-empty";
    }
    /// No paths and no parameters: the trashes are found, not named.
    [[nodiscard]] takt::Status validate(const Item& item) const override;
    [[nodiscard]] Expected<ItemPlan> plan(const Item& item, const EngineContext& context) const override;
};

/// Measures the files/ folders of the trashes. Absent when there is no trash.
class TrashProbe final : public ProbeHandler {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "trash";
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override;
    [[nodiscard]] Measurement measure(const Item& item, const EngineContext& context) const override;
};

}  // namespace house::core

#endif  // HOUSE_CORE_HANDLERS_TRASH_HANDLERS_HPP
