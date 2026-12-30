/// @file locations.hpp
/// @brief Where Housewerk keeps its own files (docs/ARCHITECTURE.md, section 7).
///
/// One set for a user (under the XDG folders of that user) and one for the whole system (under /etc, /var/lib and
/// /var/log). The files are named here and nowhere else.

#ifndef HOUSE_CORE_STORE_LOCATIONS_HPP
#define HOUSE_CORE_STORE_LOCATIONS_HPP

#include <string>

#include "platform/environment.hpp"
#include "platform/system_roots.hpp"

namespace house::core {

struct StoreLocations final {
    std::string config_dir;  ///< settings, exclusions and custom items live here
    std::string state_dir;   ///< the history lives here
    std::string log_dir;     ///< the log files live here
    std::string settings_file;
    std::string exclusions_file;
    std::string custom_items_file;
    std::string policy_file;  ///< always /etc/housewerk/policy.json: only the administrator writes it
    std::string history_file;
};

/// The files of the user @p environment describes: `$XDG_CONFIG_HOME/housewerk/...`, `$XDG_STATE_HOME/housewerk/...`.
[[nodiscard]] StoreLocations user_locations(const platform::UserEnvironment& environment);

/// The files of the whole system (`/etc/housewerk`, `/var/lib/housewerk`, `/var/log/housewerk`), below @p roots.prefix.
[[nodiscard]] StoreLocations system_locations(const platform::SystemRoots& roots);

}  // namespace house::core

#endif  // HOUSE_CORE_STORE_LOCATIONS_HPP
