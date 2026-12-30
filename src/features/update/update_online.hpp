/// @file update_online.hpp
/// @brief The request to GitHub over any HttpTransport, so a test gives it a fake. Only in a build with the check.

#ifndef HOUSE_FEATURES_UPDATE_UPDATE_ONLINE_HPP
#define HOUSE_FEATURES_UPDATE_UPDATE_ONLINE_HPP

#include <string_view>

#include "features/update/update.hpp"
#include "takt/net/http_transport.hpp"

namespace house::update {

/// Sends the one GET request (TLS, 10 seconds, no cookies, the Accept header GitHub documents) through @p transport
/// and evaluates the answer against @p current.
[[nodiscard]] CheckResult check_with(takt::HttpTransport& transport, std::string_view current);

}  // namespace house::update

#endif  // HOUSE_FEATURES_UPDATE_UPDATE_ONLINE_HPP
