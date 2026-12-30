#include "platform/users.hpp"

#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <mutex>
#include <type_traits>
#include <utility>

#include "platform/paths.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"
#include "takt/protocol/text.hpp"

namespace house::platform {

namespace {

/// Large enough for the passwd file of a big server; a larger one is read through NSS on the real system anyway.
constexpr std::size_t kMaxPasswdBytes{std::size_t{16U} * 1024U * 1024U};
constexpr std::size_t kMaxLoginDefsBytes{std::size_t{256U} * 1024U};
/// Bounds getpwent() against an NSS source that never ends (a broken LDAP enumeration).
constexpr std::size_t kMaxAccounts{1000000U};
constexpr std::uint32_t kNobodyUid{65534U};

[[nodiscard]] takt::Result<std::uint32_t> parse_uid(const std::string_view text) noexcept {
    return takt::parse_unsigned<std::uint32_t>(takt::Span<const char>{text.data(), text.size()});
}

/// Splits @p line at ':' into at most @p fields.size() parts. @return how many were found.
template <std::size_t N>
[[nodiscard]] std::size_t split_fields(const std::string_view line, std::array<std::string_view, N>& fields) {
    std::size_t count{0U};
    std::size_t index{0U};
    while ((count < N) && (index <= line.size())) {
        const std::size_t end{std::min(line.find(':', index), line.size())};
        fields[count] = line.substr(index, end - index);
        ++count;
        index = end + 1U;
    }
    return count;
}

[[nodiscard]] Account make_account(const std::string_view name, const std::uint32_t uid, const std::uint32_t gid,
                                   const std::string_view home, const std::string_view shell) {
    Account account{};
    account.name = std::string{name};
    account.uid = uid;
    account.gid = gid;
    Expected<std::string> normalized{normalize_path(home)};
    if (normalized.has_value()) {
        account.home = normalized.take();
    }
    account.shell = std::string{shell};
    return account;
}

/// Reads a whole regular file of at most @p limit bytes; empty when it is missing, too large or not a regular file.
[[nodiscard]] std::string read_small_file(const std::string& path, const std::size_t limit) {
    struct stat info{};
    if ((::stat(path.c_str(), &info) != 0) || !S_ISREG(info.st_mode)) {
        return std::string{};
    }
    std::string text(limit, '\0');
    const takt::Result<std::size_t> read{
        takt::read_text_file(path.c_str(), takt::Span<char>{text.data(), text.size()})};
    text.resize(read.value_or(0U));
    return text;
}

[[nodiscard]] std::vector<Account> accounts_from_nss() {
    std::vector<Account> accounts{};
    // getpwent() keeps its position and its entry in static state, and jobs on several threads list the accounts: one
    // at a time. Nothing else in Housewerk calls these functions, and no entry is used after the lock.
    static std::mutex listing{};
    const std::lock_guard<std::mutex> lock{listing};
    ::setpwent();                            // NOLINT(concurrency-mt-unsafe): under the lock
    for (const passwd* entry{::getpwent()};  // NOLINT(concurrency-mt-unsafe): under the lock
         (entry != nullptr) && (accounts.size() < kMaxAccounts);
         entry = ::getpwent()) {  // NOLINT(concurrency-mt-unsafe): under the lock
        if ((entry->pw_name != nullptr) && (entry->pw_dir != nullptr) && (entry->pw_shell != nullptr)) {
            accounts.push_back(
                make_account(entry->pw_name, entry->pw_uid, entry->pw_gid, entry->pw_dir, entry->pw_shell));
        }
    }
    ::endpwent();  // NOLINT(concurrency-mt-unsafe): under the lock
    return accounts;
}

[[nodiscard]] std::string_view value_after_key(const std::string_view line, const std::string_view key) noexcept {
    std::string_view value{};
    if ((line.size() > key.size()) && (line.substr(0U, key.size()) == key) &&
        ((line[key.size()] == ' ') || (line[key.size()] == '\t'))) {
        value = line.substr(key.size());
        const takt::Span<const char> trimmed{takt::trim(takt::Span<const char>{value.data(), value.size()})};
        value = std::string_view{trimmed.data(), trimmed.size()};
    }
    return value;
}

}  // namespace

std::vector<Account> parse_passwd(const std::string_view text) {
    std::vector<Account> accounts{};
    std::size_t index{0U};
    // Each pass consumes one line.
    while (index < text.size()) {
        const std::size_t end{std::min(text.find('\n', index), text.size())};
        const std::string_view line{text.substr(index, end - index)};
        index = end + 1U;
        std::array<std::string_view, 7U> fields{};
        if (line.empty() || (line.front() == '#') || (line.front() == '+') || (line.front() == '-') ||
            (split_fields(line, fields) != fields.size()) || fields[0U].empty()) {
            continue;  // comments, NIS compatibility entries and malformed lines
        }
        const takt::Result<std::uint32_t> uid{parse_uid(fields[2U])};
        const takt::Result<std::uint32_t> gid{parse_uid(fields[3U])};
        if (uid.has_value() && gid.has_value()) {
            accounts.push_back(make_account(fields[0U], uid.value(), gid.value(), fields[5U], fields[6U]));
        }
    }
    return accounts;
}

Expected<std::vector<Account>> read_accounts(const SystemRoots& roots) {
    std::vector<Account> accounts{roots.prefix.empty()
                                      ? accounts_from_nss()
                                      : parse_passwd(read_small_file(roots.path("/etc/passwd"), kMaxPasswdBytes))};
    return accounts.empty() ? Expected<std::vector<Account>>::failure(takt::Status::kNotFound)
                            : Expected<std::vector<Account>>::success(std::move(accounts));
}

UidRange parse_login_defs(const std::string_view text) {
    UidRange range{};
    std::size_t index{0U};
    while (index < text.size()) {
        const std::size_t end{std::min(text.find('\n', index), text.size())};
        const std::string_view line{text.substr(index, end - index)};
        index = end + 1U;
        const takt::Result<std::uint32_t> min{parse_uid(value_after_key(line, "UID_MIN"))};
        const takt::Result<std::uint32_t> max{parse_uid(value_after_key(line, "UID_MAX"))};
        if (min.has_value()) {
            range.min = min.value();
        }
        if (max.has_value()) {
            range.max = max.value();
        }
    }
    if (range.min > range.max) {
        range = UidRange{};  // a broken file: the defaults are safer than an empty range
    }
    return range;
}

UidRange read_uid_range(const SystemRoots& roots) {
    return parse_login_defs(read_small_file(roots.path("/etc/login.defs"), kMaxLoginDefsBytes));
}

bool is_person(const Account& account, const UidRange& range) noexcept {
    const std::string_view shell{account.shell};
    const std::string_view shell_name{name_of(shell)};
    const bool login_shell{!shell.empty() && (shell_name != "nologin") && (shell_name != "false")};
    return (account.uid >= range.min) && (account.uid <= range.max) && (account.uid != kNobodyUid) &&
           (!account.home.empty()) && (account.home != "/") && login_shell;
}

Identity make_identity(const std::uint32_t real_uid, const std::uint32_t effective_uid, const Variables& variables) {
    Identity identity{};
    identity.real_uid = real_uid;
    identity.effective_uid = effective_uid;
    if (effective_uid == 0U) {
        for (const char* const name : {"SUDO_UID", "PKEXEC_UID"}) {
            const auto found{variables.find(name)};
            if (found != variables.end()) {
                const takt::Result<std::uint32_t> uid{parse_uid(found->second)};
                if (uid.has_value() && (uid.value() != 0U)) {
                    identity.has_invoker = true;
                    identity.invoker_uid = uid.value();  // PKEXEC_UID comes second and wins (see users.hpp)
                }
            }
        }
    }
    return identity;
}

Identity current_identity() {
    static_assert(std::is_same_v<uid_t, std::uint32_t>, "Linux uids are 32-bit unsigned (glibc and musl)");
    return make_identity(::getuid(), ::geteuid(), process_variables());
}

const Account* find_account(const std::vector<Account>& accounts, const std::uint32_t uid) noexcept {
    const auto found{std::find_if(accounts.begin(), accounts.end(),
                                  [uid](const Account& account) noexcept { return account.uid == uid; })};
    return (found == accounts.end()) ? nullptr : &*found;
}

const Account* find_account(const std::vector<Account>& accounts, const std::string_view name) noexcept {
    const auto found{std::find_if(accounts.begin(), accounts.end(),
                                  [name](const Account& account) noexcept { return account.name == name; })};
    return (found == accounts.end()) ? nullptr : &*found;
}

}  // namespace house::platform
