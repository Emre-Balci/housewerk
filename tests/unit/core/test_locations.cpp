#include <string>

#include "core/store/locations.hpp"
#include "platform/environment.hpp"
#include "platform/system_roots.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

using house::core::StoreLocations;

TEST_CASE(user_locations_follow_the_xdg_folders) {
    const auto environment{house::platform::make_user_environment(
        "ann", "/home/ann", house::platform::Variables{{"XDG_STATE_HOME", "/data/state"}}, "")};
    REQUIRE(environment.has_value());
    const StoreLocations locations{house::core::user_locations(environment.value())};
    CHECK(locations.config_dir == "/home/ann/.config/housewerk");
    CHECK(locations.settings_file == "/home/ann/.config/housewerk/settings.json");
    CHECK(locations.exclusions_file == "/home/ann/.config/housewerk/exclusions.txt");
    CHECK(locations.custom_items_file == "/home/ann/.config/housewerk/custom-items.json");
    CHECK(locations.state_dir == "/data/state/housewerk");
    CHECK(locations.history_file == "/data/state/housewerk/history.jsonl");
    CHECK(locations.log_dir == "/data/state/housewerk/logs");
    CHECK(locations.policy_file == "/etc/housewerk/policy.json");
}

TEST_CASE(system_locations_are_below_the_prefix) {
    const StoreLocations real{house::core::system_locations(house::platform::SystemRoots{})};
    CHECK(real.config_dir == "/etc/housewerk");
    CHECK(real.settings_file == "/etc/housewerk/settings.json");
    CHECK(real.exclusions_file == "/etc/housewerk/exclusions.txt");
    CHECK(real.custom_items_file == "/etc/housewerk/custom-items.json");
    CHECK(real.policy_file == "/etc/housewerk/policy.json");
    CHECK(real.state_dir == "/var/lib/housewerk");
    CHECK(real.history_file == "/var/lib/housewerk/history.jsonl");
    CHECK(real.log_dir == "/var/log/housewerk");

    const StoreLocations fixture{house::core::system_locations(house::platform::SystemRoots{"/tmp/fixture"})};
    CHECK(fixture.settings_file == "/tmp/fixture/etc/housewerk/settings.json");
    CHECK(fixture.policy_file == "/tmp/fixture/etc/housewerk/policy.json");
    CHECK(fixture.history_file == "/tmp/fixture/var/lib/housewerk/history.jsonl");
    CHECK(fixture.log_dir == "/tmp/fixture/var/log/housewerk");
}
