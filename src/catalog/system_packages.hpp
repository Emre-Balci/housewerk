/// @file system_packages.hpp
/// @brief The distribution's package manager (apt/dpkg, dnf/rpm, pacman): packages nothing needs any more, leftover
///        configuration of removed packages, old kernels, and large packages the user installed. Every removal names
///        its packages explicitly in the command, so the plan the user confirms says exactly which packages go.

#ifndef HOUSE_CATALOG_SYSTEM_PACKAGES_HPP
#define HOUSE_CATALOG_SYSTEM_PACKAGES_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/registry/handlers.hpp"
#include "platform/spawn.hpp"
#include "takt/core/status.hpp"

namespace house::catalog {

/// One package of `dpkg-query -W -f='${db:Status-Abbrev}\t${Package}\t${Installed-Size}\t${Essential}\t${Priority}\n'`.
struct DpkgPackage final {
    std::string status;  ///< "ii", "rc"...
    std::string name;
    std::uint64_t bytes{0U};
    bool essential{false};  ///< Essential: yes, or priority required/important
};

[[nodiscard]] std::vector<DpkgPackage> parse_dpkg_list(std::string_view output);
/// @return the package names of the "Remv" lines of `apt-get -s autoremove`.
[[nodiscard]] std::vector<std::string> parse_apt_removals(std::string_view output);
/// @return the non-empty lines of @p output, trimmed: lists of names (apt-mark, pacman -Qdtq, dnf repoquery).
[[nodiscard]] std::vector<std::string> parse_names(std::string_view output);
/// @return the sum of "Installed Size : 1.5 MiB" lines of `pacman -Qi` (binary units).
[[nodiscard]] std::uint64_t parse_pacman_sizes(std::string_view output);

/// The manager's leftovers and large user-installed packages, for the managers found (search path for tests).
class SystemPackagesProvider final : public core::ItemProvider {
public:
    explicit SystemPackagesProvider(std::string search_path = std::string{platform::kSafePath})
        : search_path_{std::move(search_path)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return "system-packages";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;

private:
    void provide_apt(core::ItemSink& sink) const;
    void provide_dnf(core::ItemSink& sink) const;
    void provide_pacman(core::ItemSink& sink) const;

    std::string search_path_;
};

/// The probe "package-size": the installed size of the packages in `packages`, as `manager` (dpkg, rpm, pacman)
/// reports it. Absent when the manager is not installed. Manager "dpkg-config" (removed packages' leftover
/// configuration) counts the packages and reports no size: their installed size says nothing about what is left.
class PackageSizeProbe final : public core::ProbeHandler {
public:
    explicit PackageSizeProbe(std::string search_path = std::string{platform::kSafePath})
        : search_path_{std::move(search_path)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return "package-size";
    }
    [[nodiscard]] takt::Status validate(const core::Item& item) const override;
    [[nodiscard]] core::Measurement measure(const core::Item& item, const core::EngineContext& context) const override;

private:
    std::string search_path_;
};

/// Packages above this size, installed by the user, are offered one by one.
inline constexpr std::uint64_t kLargePackageBytes{std::uint64_t{50U} << 20U};

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_SYSTEM_PACKAGES_HPP
