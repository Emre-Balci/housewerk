// The update check's request, through a fake transport: what is asked of GitHub, and what comes of each answer.
// Only built with the update check (HOUSE_UPDATE_CHECK and takt::net). Nothing here reaches the network.

#include <cstring>
#include <string>

#include "features/update/update_online.hpp"
#include "test_framework.hpp"

namespace up = house::update;

namespace {

class FakeTransport final : public takt::HttpTransport {
public:
    FakeTransport(const takt::Status status, const std::int32_t code, std::string body)
        : status_{status}, code_{code}, body_{std::move(body)} {}

    [[nodiscard]] takt::Status send(const takt::HttpRequest& request, takt::Span<char> body,
                                    takt::HttpResponse& response) noexcept override {
        ++calls;
        host = std::string{request.host};
        target = std::string{request.target};
        header = std::string{request.header_name} + ": " + std::string{request.header_value};
        method = request.method;
        timeout_ms = std::chrono::duration_cast<std::chrono::milliseconds>(request.timeout).count();
        capacity = body.size();
        if (takt::is_ok(status_)) {
            response.status_code = code_;
            response.body_size = (body_.size() <= body.size()) ? body_.size() : 0U;
            if (response.body_size != 0U) {
                std::memcpy(body.data(), body_.data(), body_.size());
            }
        }
        return status_;
    }

    int calls{0};
    std::string host;
    std::string target;
    std::string header;
    takt::HttpMethod method{takt::HttpMethod::kPost};
    std::int64_t timeout_ms{0};
    std::size_t capacity{0U};

private:
    takt::Status status_;
    std::int32_t code_;
    std::string body_;
};

}  // namespace

TEST_CASE(update_online_asks_github_for_the_latest_release) {
    FakeTransport transport{takt::Status::kOk, 200, R"({"tag_name":"v0.2.0","html_url":"https://github.com/o/r"})"};
    const up::CheckResult result{up::check_with(transport, "0.1.0")};
    CHECK(transport.calls == 1);
    CHECK(transport.host == "api.github.com");
    CHECK(transport.target == "/repos/Emre-Balci/housewerk/releases/latest");
    CHECK(transport.method == takt::HttpMethod::kGet);
    CHECK(transport.header == "Accept: application/vnd.github+json");
    CHECK(transport.timeout_ms == 10000);
    CHECK(transport.capacity == up::kMaxBodyBytes);
    CHECK(result.outcome == up::Outcome::kNewer);
    CHECK(result.url == "https://github.com/o/r");
}

TEST_CASE(update_online_reports_a_private_repository_honestly) {
    FakeTransport transport{takt::Status::kOk, 404, R"({"message":"Not Found"})"};
    const up::CheckResult result{up::check_with(transport, "0.1.0")};
    CHECK(result.outcome == up::Outcome::kFailed);
    CHECK(result.message.find("private") != std::string::npos);
}

TEST_CASE(update_online_reports_network_errors) {
    FakeTransport timeout{takt::Status::kTimeout, 0, ""};
    CHECK(up::check_with(timeout, "0.1.0").outcome == up::Outcome::kFailed);
    FakeTransport down{takt::Status::kDisconnected, 0, ""};
    const up::CheckResult result{up::check_with(down, "0.1.0")};
    CHECK(result.outcome == up::Outcome::kFailed);
    CHECK(result.status == takt::Status::kDisconnected);
}

TEST_CASE(update_online_is_built_with_the_network) {
    CHECK(up::network_built());
}
