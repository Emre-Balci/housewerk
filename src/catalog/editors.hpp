/// @file editors.hpp
/// @brief Old versions that editors and IDEs leave behind: VS Code (and VSCodium, Cursor, the VS Code server)
///        extension versions that are no longer the installed one, and JetBrains caches of older IDE versions.

#ifndef HOUSE_CATALOG_EDITORS_HPP
#define HOUSE_CATALOG_EDITORS_HPP

#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/registry/handlers.hpp"

namespace house::catalog {

/// For each target user and each of VS Code, VSCodium, Cursor and the VS Code server: one item with the extension
/// folders that are an older version of an extension also present, or that the editor itself marked obsolete,
/// except any folder its extensions.json lists as installed.
class ExtensionVersionsProvider final : public core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "editor-extensions";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;
};

/// For each target user: one item with the cache folders (~/.cache/JetBrains/<Product><version>) and plugin
/// folders (~/.local/share/JetBrains/<Product><version>) of every JetBrains IDE version older than the newest one
/// of the same product. Settings (~/.config/JetBrains) are not touched.
class JetBrainsProvider final : public core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "jetbrains";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;
};

/// @return the names of the extension folders to remove among @p names: older versions of an extension with a
///         newer folder, and the @p obsolete ones; never one of @p installed.
[[nodiscard]] std::vector<std::string> old_extension_folders(const std::vector<std::string>& names,
                                                             const std::set<std::string, std::less<>>& installed,
                                                             const std::set<std::string, std::less<>>& obsolete);

/// @return the names among @p names of JetBrains folders older than the newest of the same product.
[[nodiscard]] std::vector<std::string> old_product_folders(const std::vector<std::string>& names);

/// @return the relativeLocation of every extension listed in an extensions.json text (none when it does not parse).
[[nodiscard]] std::set<std::string, std::less<>> installed_extensions(std::string_view json);

/// @return the names an .obsolete file (`{"name": true, ...}`) marks (none when it does not parse).
[[nodiscard]] std::set<std::string, std::less<>> obsolete_extensions(std::string_view json);

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_EDITORS_HPP
