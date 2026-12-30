/// @file users.hpp
/// @brief The accounts of the system, and whose files this run works on.
///
/// Housewerk cleans one account's files with that account's own credentials (AGENTS.md, "Safety rules"). This file
/// says which accounts exist and which one a run is for; it changes no credentials (privileges.hpp does that).

#ifndef HOUSE_PLATFORM_USERS_HPP
#define HOUSE_PLATFORM_USERS_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/environment.hpp"
#include "platform/expected.hpp"
#include "platform/system_roots.hpp"

namespace house::platform {

struct Account final {
    std::string name;
    std::uint32_t uid{0U};
    std::uint32_t gid{0U};
    std::string home;  ///< normalized; empty when the entry's home is not an absolute path without ".."
    std::string shell;
};

/// Parses passwd text (`name:password:uid:gid:gecos:home:shell` per line). Malformed lines are skipped.
[[nodiscard]] std::vector<Account> parse_passwd(std::string_view text);

/// @return every account. On the real system (an empty roots.prefix) through getpwent(), so accounts of LDAP, SSSD
///         and other NSS sources count too (a static musl build sees only /etc/passwd); with a prefix, from
///         <prefix>/etc/passwd. kNotFound when no account could be read.
/// Any thread may call it: calls wait for one another, as long as an NSS source takes to answer.
[[nodiscard]] Expected<std::vector<Account>> read_accounts(const SystemRoots& roots);

/// The range of uids that belong to people, from login.defs (UID_MIN, UID_MAX); 1000 to 60000 by default.
struct UidRange final {
    std::uint32_t min{1000U};
    std::uint32_t max{60000U};
};
[[nodiscard]] UidRange parse_login_defs(std::string_view text);
[[nodiscard]] UidRange read_uid_range(const SystemRoots& roots);

/// @return true for an account of a person: uid within @p range, not `nobody` (65534), an absolute home other than
///         "/", and a shell that allows logging in (not nologin or false).
[[nodiscard]] bool is_person(const Account& account, const UidRange& range) noexcept;

/// Who this process is, and for whom it works.
struct Identity final {
    std::uint32_t real_uid{0U};
    std::uint32_t effective_uid{0U};
    /// When running as root through sudo or pkexec: the uid of the person who asked (SUDO_UID, PKEXEC_UID).
    bool has_invoker{false};
    std::uint32_t invoker_uid{0U};

    [[nodiscard]] bool is_root() const noexcept {
        return effective_uid == 0U;
    }
    /// @return true when there is an account whose own files this run cleans by default: the invoker as root, the
    ///         process's own account otherwise. Root logged in directly has none: only system items, unless the
    ///         user names accounts (--user, --all-users).
    [[nodiscard]] bool has_target() const noexcept {
        return is_root() ? has_invoker : true;
    }
    /// @pre has_target()
    [[nodiscard]] std::uint32_t target_uid() const noexcept {
        return is_root() ? invoker_uid : real_uid;
    }
};

/// Works out the identity from the uids and the environment. SUDO_UID and PKEXEC_UID are trusted only when
/// @p effective_uid is 0: anyone can set them, but only root can act on them, and root may act for anyone anyway.
/// A value that is not a uid other than 0 is ignored. pkexec's variable wins when both are set (pkexec clears sudo's
/// environment, so both means pkexec ran inside sudo, and pkexec's is the nearer request).
[[nodiscard]] Identity make_identity(std::uint32_t real_uid, std::uint32_t effective_uid, const Variables& variables);

/// @return this process's identity (getuid, geteuid and its environment).
[[nodiscard]] Identity current_identity();

/// @return the account with @p uid, or nullptr.
[[nodiscard]] const Account* find_account(const std::vector<Account>& accounts, std::uint32_t uid) noexcept;
/// @return the account called @p name, or nullptr.
[[nodiscard]] const Account* find_account(const std::vector<Account>& accounts, std::string_view name) noexcept;

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_USERS_HPP
