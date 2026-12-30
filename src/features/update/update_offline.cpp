// A build without the update check (HOUSE_UPDATE_CHECK=OFF, or no libcurl): no network code at all.

#include "features/update/update.hpp"

namespace house::update {

bool network_built() noexcept {
    return false;
}

CheckResult check_online(const std::string_view current) {
    CheckResult result{};
    result.outcome = Outcome::kNotBuilt;
    result.current = std::string{current};
    result.message = std::string{not_built_message()};
    return result;
}

}  // namespace house::update
