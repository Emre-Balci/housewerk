#include "core/model/item_paths.hpp"

namespace house::core {

const platform::UserEnvironment* environment_for_item(const Item& item, const std::vector<TargetUser>& users) noexcept {
    const platform::UserEnvironment* found{nullptr};
    for (const TargetUser& user : users) {
        if (!item.has_owner || (user.account.uid == item.owner.uid)) {
            found = &user.environment;
            break;
        }
    }
    return found;
}

std::vector<std::string> expanded_item_paths(const Item& item, const std::vector<TargetUser>& users) {
    std::vector<std::string> paths{};
    const platform::UserEnvironment* const found{environment_for_item(item, users)};
    if ((found == nullptr) && item.has_owner) {
        return paths;
    }
    const platform::UserEnvironment none{};
    for (const std::string& pattern : item.paths) {
        const Expected<std::string> expanded{platform::expand_path(pattern, (found != nullptr) ? *found : none)};
        if (expanded.has_value()) {
            paths.push_back(expanded.value());
        }
    }
    return paths;
}

}  // namespace house::core
