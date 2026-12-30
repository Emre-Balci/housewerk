#include "core/store/locations.hpp"

#include "platform/paths.hpp"

namespace house::core {

namespace {

constexpr const char* kPolicyFile{"/etc/housewerk/policy.json"};

}  // namespace

StoreLocations user_locations(const platform::UserEnvironment& environment) {
    StoreLocations locations{};
    locations.config_dir = platform::join_path(environment.config_home, "housewerk");
    locations.state_dir = platform::join_path(environment.state_home, "housewerk");
    locations.log_dir = platform::join_path(locations.state_dir, "logs");
    locations.settings_file = platform::join_path(locations.config_dir, "settings.json");
    locations.exclusions_file = platform::join_path(locations.config_dir, "exclusions.txt");
    locations.custom_items_file = platform::join_path(locations.config_dir, "custom-items.json");
    locations.policy_file = kPolicyFile;
    locations.history_file = platform::join_path(locations.state_dir, "history.jsonl");
    return locations;
}

StoreLocations system_locations(const platform::SystemRoots& roots) {
    StoreLocations locations{};
    locations.config_dir = roots.path("/etc/housewerk");
    locations.state_dir = roots.path("/var/lib/housewerk");
    locations.log_dir = roots.path("/var/log/housewerk");
    locations.settings_file = roots.path("/etc/housewerk/settings.json");
    locations.exclusions_file = roots.path("/etc/housewerk/exclusions.txt");
    locations.custom_items_file = roots.path("/etc/housewerk/custom-items.json");
    locations.policy_file = roots.path("/etc/housewerk/policy.json");
    locations.history_file = roots.path("/var/lib/housewerk/history.jsonl");
    return locations;
}

}  // namespace house::core
