/// @file packages.hpp
/// @brief Installed packages and what package managers leave behind: snaps and their disabled revisions, flatpak
///        apps. Every package item is in the group `packages`: never ticked, and cleaned without a person only when
///        named one by one (ARCHITECTURE.md 6.5). Removal goes through the manager's own command, never by deleting files.
///
/// The providers ask the managers what is installed while the catalog is built (`snap list --all`, `flatpak list`),
/// through programs found in a search path that tests can replace with fakes.

#ifndef HOUSE_CATALOG_PACKAGES_HPP
#define HOUSE_CATALOG_PACKAGES_HPP

#include <string>
#include <string_view>
#include <vector>

#include "core/registry/handlers.hpp"
#include "platform/spawn.hpp"

namespace house::catalog {

/// One line of `snap list --all`.
struct SnapEntry final {
    std::string name;
    std::string revision;
    bool disabled{false};
    bool base{false};  ///< a base or snapd itself, which other snaps need
};

/// @return the snaps of `snap list --all` output (the header and malformed lines skipped).
[[nodiscard]] std::vector<SnapEntry> parse_snap_list(std::string_view output);

/// @return true for snaps other snaps rely on (bases, snapd, shared content: gnome-*, gtk-common-themes,
///         kde-frameworks-*, mesa-*): never offered for removal.
[[nodiscard]] bool is_shared_snap(const SnapEntry& snap) noexcept;

/// One installed flatpak app.
struct FlatpakApp final {
    std::string id;
    bool system{true};  ///< installed for the whole system (else for the user running flatpak)
};

/// @return the apps of `flatpak list --app --columns=application,installation` output.
[[nodiscard]] std::vector<FlatpakApp> parse_flatpak_list(std::string_view output);

/// Snaps: one item per removable snap (packages: `snap remove`), and one per disabled revision of any snap (system:
/// `snap remove NAME --revision=R`, ticked: snapd keeps them only to roll back).
class SnapProvider final : public core::ItemProvider {
public:
    explicit SnapProvider(std::string search_path = std::string{platform::kSafePath})
        : search_path_{std::move(search_path)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return "snaps";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;

private:
    std::string search_path_;
};

/// Flatpak apps: one item per app (packages: `flatpak uninstall`), system ones always, the user's own when this run
/// is that user (flatpak run as root lists root's).
class FlatpakProvider final : public core::ItemProvider {
public:
    explicit FlatpakProvider(std::string search_path = std::string{platform::kSafePath})
        : search_path_{std::move(search_path)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return "flatpaks";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;

private:
    std::string search_path_;
};

/// AppImages the user keeps (~/Applications, ~/AppImages, ~/.local/bin): one packages item each, deleted as a file.
class AppImageProvider final : public core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "appimages";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;
};

/// Runs @p arguments (the program found in @p search_path) and @return its output; empty when it is not installed or
/// fails. For the providers' questions to package managers: a short timeout, the C locale.
[[nodiscard]] std::string ask_program(const std::vector<std::string>& arguments, const std::string& search_path);

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_PACKAGES_HPP
