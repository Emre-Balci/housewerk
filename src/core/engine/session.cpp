#include "core/engine/session.hpp"

#include <atomic>
#include <utility>

#include "core/catalog/catalog.hpp"
#include "core/clock.hpp"
#include "core/engine/scan.hpp"
#include "core/guards/exclusions.hpp"
#include "core/guards/policy.hpp"
#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"
#include "platform/expected.hpp"
#include "platform/mounts.hpp"
#include "platform/trusted_file.hpp"
#include "platform/users.hpp"

static_assert(std::atomic<bool>::is_always_lock_free);

namespace house::core {

namespace {

constexpr std::size_t kMaxExclusionsBytes{std::size_t{1U} << 20U};
constexpr std::size_t kMaxCustomItemsBytes{std::size_t{4U} << 20U};

[[nodiscard]] std::unique_ptr<Session> fail(SessionError& error, const takt::Status status, std::string message) {
    error.status = status;
    error.message = std::move(message);
    return nullptr;
}

/// The environment of @p account: this process's variables when it is the process's own account (not as root, whose
/// variables are root's), the specification's defaults otherwise; then the account's user-dirs.dirs.
[[nodiscard]] Expected<platform::UserEnvironment> environment_of(const platform::Account& account, const bool own) {
    const platform::Variables variables{own ? platform::process_variables() : platform::Variables{}};
    Expected<platform::UserEnvironment> first{
        platform::make_user_environment(account.name, account.home, variables, std::string_view{})};
    if (!first.has_value()) {
        return first;
    }
    const std::string user_dirs{platform::read_user_dirs(first.value().config_home)};
    return platform::make_user_environment(account.name, account.home, variables, user_dirs);
}

/// Adds the entries of @p from to @p into.
void merge(Exclusions& into, const Exclusions& from) {
    for (const std::string& path : from.paths()) {
        static_cast<void>(into.add_path(path));  // cannot fail: it was in a list already
    }
    for (const std::string& id : from.items()) {
        static_cast<void>(into.add_item(id));  // cannot fail: it was in a list already
    }
}

/// Reads the exclusions file @p file (absent: none) for @p environment into @p into; problems go to @p issues.
void read_exclusions(const std::string& file, const platform::UserEnvironment& environment, Exclusions& into,
                     std::vector<LoadIssue>& issues) {
    const Expected<std::string> text{read_small_file(file, kMaxExclusionsBytes)};
    if (text.has_value()) {
        const Exclusions parsed{Exclusions::parse(text.value(), environment)};
        for (const IgnoredLine& line : parsed.ignored()) {
            issues.push_back(
                LoadIssue{file, {}, fill(tr("line {0} ignored: {1}"), {std::to_string(line.line), line.reason})});
        }
        merge(into, parsed);
    } else if (text.status() != takt::Status::kNotFound) {
        issues.push_back(LoadIssue{file, {}, std::string{tr("cannot be read")}});
    } else {
        // No exclusions.
    }
}

/// Reads the custom items of @p file into a provider named @p provider; for one owner when @p only_uid is set.
void add_custom_items(const std::string& file, const std::string& provider, const bool only_owner,
                      const std::uint32_t owner_uid, Registries& registries, std::vector<LoadIssue>& issues) {
    const Expected<std::string> text{read_small_file(file, kMaxCustomItemsBytes)};
    if (!text.has_value()) {
        if (text.status() != takt::Status::kNotFound) {
            issues.push_back(LoadIssue{file, {}, "cannot be read"});
        }
        return;
    }
    ItemTemplates templates{};
    if (!takt::is_ok(load_templates(text.value(), file, true, registries, templates, issues))) {
        return;
    }
    templates.only_owner = only_owner;
    templates.owner_uid = owner_uid;
    if (!takt::is_ok(registries.providers.add(std::make_unique<TemplateProvider>(provider, std::move(templates))))) {
        issues.push_back(LoadIssue{file, {}, std::string{tr("its items could not be added")}});
    }
}

/// The accounts this run works for. @return kOk, or an error with @p message.
[[nodiscard]] takt::Status choose_users(const std::vector<platform::Account>& accounts,
                                        const platform::Identity& identity, const SessionOptions& options,
                                        const platform::UidRange& range, std::vector<platform::Account>& chosen,
                                        std::string& message) {
    takt::Status status{takt::Status::kOk};
    if ((options.all_users || !options.users.empty()) && !identity.is_root()) {
        const platform::Account* const self{platform::find_account(accounts, identity.real_uid)};
        const bool only_self{!options.all_users && (options.users.size() == 1U) && (self != nullptr) &&
                             (options.users.front() == self->name)};
        if (!only_self) {
            message = std::string{tr("--user and --all-users need root (run with sudo)")};
            return takt::Status::kPermissionDenied;
        }
    }
    if (options.all_users) {
        for (const platform::Account& account : accounts) {
            if (platform::is_person(account, range)) {
                chosen.push_back(account);
            }
        }
    } else if (!options.users.empty()) {
        for (const std::string& name : options.users) {
            const platform::Account* const account{platform::find_account(accounts, std::string_view{name})};
            if (account == nullptr) {
                message = fill(tr("there is no account \"{0}\""), {name});
                status = takt::Status::kNotFound;
                break;
            }
            chosen.push_back(*account);
        }
    } else if (identity.has_target()) {
        const platform::Account* const account{platform::find_account(accounts, identity.target_uid())};
        if (account != nullptr) {
            chosen.push_back(*account);
        }
    } else {
        // Root logged in directly: system items only.
    }
    return status;
}

}  // namespace

std::unique_ptr<Session> Session::open(Registries registries, const SessionOptions& options, SessionError& error) {
    auto session{std::make_unique<Session>()};
    session->registries_ = std::move(registries);
    CatalogContext& catalog{session->catalog_};
    catalog.roots = options.roots;
    catalog.identity = platform::current_identity();
    catalog.light = options.light;

    Expected<std::vector<platform::Account>> accounts{platform::read_accounts(options.roots)};
    if (!accounts.has_value()) {
        return fail(error, accounts.status(), std::string{tr("the accounts of this system cannot be read")});
    }
    std::vector<platform::Account> chosen{};
    std::string message{};
    const takt::Status users{choose_users(accounts.value(), catalog.identity, options,
                                          platform::read_uid_range(options.roots), chosen, message)};
    if (!takt::is_ok(users)) {
        return fail(error, users, message);
    }
    for (const platform::Account& account : chosen) {
        const bool own{options.use_process_variables && !catalog.identity.is_root() &&
                       (account.uid == catalog.identity.real_uid)};
        Expected<platform::UserEnvironment> environment{environment_of(account, own)};
        if (!environment.has_value()) {
            session->issues_.push_back(
                LoadIssue{"accounts", {}, fill(tr("{0} has no usable home folder"), {account.name})});
            continue;
        }
        catalog.users.push_back(TargetUser{account, environment.take()});
    }

    Expected<std::vector<platform::Mount>> mounts{platform::read_mounts(options.roots)};
    if (!mounts.has_value()) {
        return fail(error, mounts.status(), std::string{tr("the mounted file systems cannot be read")});
    }
    catalog.mounts = mounts.take();
    catalog.wsl = platform::is_wsl(options.roots);

    GuardInputs inputs{};
    const takt::Status policy{read_policy(options.roots, inputs.policy)};
    if (!takt::is_ok(policy)) {
        std::string why{tr("/etc/housewerk/policy.json is not valid")};
        if (platform::folder_closed_to_us(options.roots.path("/etc/housewerk"))) {
            // Made 0700 by a root run of an older Housewerk: the policy may exist, so it is not taken as absent.
            why =
                std::string{tr("/etc/housewerk cannot be entered by this account, so the system's policy cannot be "
                               "checked; an administrator can fix it with: sudo chmod 755 /etc/housewerk")};
        } else if (policy == takt::Status::kPermissionDenied) {
            why = std::string{tr("/etc/housewerk/policy.json must be a regular file only root can change")};
        } else {
            // Not valid.
        }
        return fail(error, policy, why);
    }

    // Where this run keeps its files, and the system's exclusions and custom items, which apply to everyone.
    const StoreLocations system{system_locations(options.roots)};
    session->locations_ = system;
    if (!catalog.identity.is_root() && !catalog.users.empty()) {
        session->locations_ = user_locations(catalog.users.front().environment);
    }
    read_exclusions(system.exclusions_file, platform::UserEnvironment{}, inputs.exclusions, session->issues_);
    if (!options.custom_items_file.empty()) {
        add_custom_items(options.custom_items_file, "custom-file", false, 0U, session->registries_, session->issues_);
    } else {
        add_custom_items(system.custom_items_file, "custom-system", false, 0U, session->registries_, session->issues_);
    }
    for (std::size_t index{0U}; index < catalog.users.size(); ++index) {
        const TargetUser& user{catalog.users[index]};
        const StoreLocations own{user_locations(user.environment)};
        read_exclusions(own.exclusions_file, user.environment, inputs.exclusions, session->issues_);
        if (options.custom_items_file.empty()) {
            add_custom_items(own.custom_items_file, "custom-" + std::to_string(index + 1U), true, user.account.uid,
                             session->registries_, session->issues_);
        }
    }

    inputs.mounts = catalog.mounts;
    inputs.accounts = accounts.take();
    inputs.users = catalog.users;
    session->guards_ = std::make_unique<Guards>(std::move(inputs));
    catalog.guards = session->guards_.get();
    session->items_ = build_items(session->registries_, catalog, *session->guards_, session->issues_);
    return session;
}

EngineContext Session::engine_context(const std::atomic<bool>* const cancel) const noexcept {
    EngineContext context{};
    context.catalog = &catalog_;
    context.cancel = cancel;
    context.now_unix = wall_now();
    return context;
}

std::size_t Session::find_item(const std::string_view id) const noexcept {
    std::size_t index{0U};
    while ((index < items_.size()) && (items_[index].id != id)) {
        ++index;
    }
    return index;
}

}  // namespace house::core
