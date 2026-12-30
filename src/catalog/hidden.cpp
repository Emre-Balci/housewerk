#include "catalog/hidden.hpp"

#include <string>
#include <utility>
#include <vector>

#include "catalog/tagged_caches.hpp"
#include "core/model/item_builder.hpp"
#include "core/store/atomic_file.hpp"
#include "platform/expected.hpp"
#include "platform/users.hpp"

namespace house::catalog {

namespace {

constexpr std::size_t kMaxPasswdBytes{std::size_t{8U} << 20U};

[[nodiscard]] bool is_target(const core::CatalogContext& context, const platform::Account& account) noexcept {
    bool target{false};
    for (const core::TargetUser& user : context.users) {
        if (user.account.uid == account.uid) {
            target = true;
            break;
        }
    }
    return target;
}

}  // namespace

void OtherHomesProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    const Expected<std::string> passwd{core::read_small_file(context.roots.path("/etc/passwd"), kMaxPasswdBytes)};
    if (!passwd.has_value()) {
        return;
    }
    const platform::UidRange range{platform::read_uid_range(context.roots)};
    for (const platform::Account& account : platform::parse_passwd(passwd.value())) {
        const std::string part{id_part_of(account.name)};
        if (!platform::is_person(account, range) || is_target(context, account) || account.home.empty() ||
            part.empty()) {
            continue;
        }
        std::string description{"Everything in the home folder of "};
        description += account.name;
        description += " (";
        description += account.home;
        description +=
            "), as a whole: files, caches and settings together. Only administrator rights can read what other users "
            "keep private, so a scan as an ordinary user cannot measure it. Shown for information: Housewerk never "
            "deletes a home. To clean that user's caches, run Housewerk for that user.";
        core::ItemBuilder builder{"hidden.home." + part, "Home of " + account.name, core::Group::kReference};
        builder.description(std::move(description))
            .tag("hidden")
            .tag("reference")
            .system_scope()
            .count_in_total(false)
            .probe("size")
            .path(account.home);
        sink.add(builder.take());
    }
}

}  // namespace house::catalog
