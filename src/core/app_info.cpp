#include "core/app_info.hpp"

#include "house/version.hpp"
#include "takt/core/version.hpp"

namespace house::core {

std::string_view version() noexcept {
    return std::string_view{HOUSE_VERSION_STRING};
}

std::string_view takt_version() noexcept {
    return std::string_view{TAKT_VERSION_STRING};
}

}  // namespace house::core
