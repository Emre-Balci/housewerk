// The update check's only network code: one HTTPS GET through takt::net, only in a build with HOUSE_UPDATE_CHECK.

#include "features/update/update_online.hpp"
#include "core/text.hpp"

#include <vector>

#include "takt/net/http_client.hpp"
#include "takt/time/clock.hpp"

namespace house::update {

using core::tr;

bool network_built() noexcept {
    return true;
}

CheckResult check_with(takt::HttpTransport& transport, const std::string_view current) {
    takt::HttpRequest request{};
    request.method = takt::HttpMethod::kGet;
    request.host = kReleaseHost;
    request.target = kReleaseTarget;
    request.header_name = "Accept";
    request.header_value = "application/vnd.github+json";
    request.timeout = takt::Duration{std::chrono::seconds{kRequestTimeoutSeconds}};
    std::vector<char> body(kMaxBodyBytes);
    takt::HttpResponse response{};
    const takt::Status status{transport.send(request, takt::Span<char>{body}, response)};
    const std::size_t size{(response.body_size <= body.size()) ? response.body_size : 0U};
    return evaluate_answer(status, response.status_code, std::string_view{body.data(), size}, current);
}

CheckResult check_online(const std::string_view current) {
    const std::string agent{user_agent(current)};
    takt::HttpClient client{};
    CheckResult result{};
    if (!takt::is_ok(takt::initialize_network()) || !client.set_user_agent(agent)) {
        result.status = takt::Status::kSystemError;
        result.current = std::string{current};
        result.message =
            std::string{tr("The network library could not start, so the update check cannot say whether "
                           "a newer version exists.")};
        return result;
    }
    result = check_with(client, current);
    client.close();
    takt::shutdown_network();
    return result;
}

}  // namespace house::update
