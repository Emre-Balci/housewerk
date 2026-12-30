/// @file hidden.hpp
/// @brief What only administrator rights can measure: the homes of the other users, as a whole.

#ifndef HOUSE_CATALOG_HIDDEN_HPP
#define HOUSE_CATALOG_HIDDEN_HPP

#include <string_view>

#include "core/registry/handlers.hpp"

namespace house::catalog {

/// For each account of a person (login.defs' uid range, a login shell, a home) in <roots>/etc/passwd that is not one
/// of the run's target users: a system-scope reference item with the size of its home as a whole. Reference items
/// are measured and never cleaned: the files of another user are cleaned by a run for that user (--user,
/// --all-users). Accounts that only an NSS source (LDAP, SSSD) knows are not listed.
class OtherHomesProvider final : public core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "other-homes";
    }
    void provide(const core::CatalogContext& context, core::ItemSink& sink) const override;
};

}  // namespace house::catalog

#endif  // HOUSE_CATALOG_HIDDEN_HPP
