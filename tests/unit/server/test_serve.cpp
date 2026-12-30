// The server, driven line by line over a fixture session whose items live in the test's own temporary folder. The
// fixture's account is this process's, as "tester"; as root that account would be root's invoker, so these tests
// describe a user's run.

#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/engine/session.hpp"
#include "core/handlers/builtin.hpp"
#include "core/model/item_builder.hpp"
#include "platform/fs_delete.hpp"
#include "server/client.hpp"
#include "server/serve.hpp"
#include "takt/core/status.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] bool write_text(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

[[nodiscard]] bool exists(const std::string& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

/// One item: the folder <base>/cache, deleted as a whole.
class CacheProvider final : public house::core::ItemProvider {
public:
    explicit CacheProvider(std::string base) : base_{std::move(base)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return "fixture";
    }
    void provide(const house::core::CatalogContext& context, house::core::ItemSink& sink) const override {
        for (const house::core::TargetUser& user : context.users) {
            house::core::ItemOwner owner{};
            owner.user = user.account.name;
            owner.uid = user.account.uid;
            owner.gid = user.account.gid;
            owner.home = user.environment.home;
            sink.add(house::core::ItemBuilder{"test.cache", "Test cache", house::core::Group::kSafe}
                         .action("delete")
                         .probe("size")
                         .path(base_ + "/cache")
                         .owned_by(std::move(owner))
                         .take());
        }
    }

private:
    std::string base_;
};

/// A fixture system (passwd with this account, one local mount at "/") and a server writing into `lines`.
struct Rig final {
    test::TempDirectory folder;
    std::string base;
    std::unique_ptr<house::core::Session> session;
    std::vector<std::string> lines;
    std::atomic<bool> cancel{false};
    std::unique_ptr<house::server::Server> server;

    Rig() {
        const house::Expected<std::string> real{house::platform::real_path_of(folder.path() + "/x")};
        CHECK(real.has_value());
        base = real.value().substr(0U, real.value().size() - 2U);
        const std::string uid{std::to_string(::getuid())};
        CHECK(::mkdir((base + "/etc").c_str(), 0700) == 0);
        CHECK(::mkdir((base + "/proc").c_str(), 0700) == 0);
        CHECK(::mkdir((base + "/proc/self").c_str(), 0700) == 0);
        CHECK(::mkdir((base + "/home").c_str(), 0700) == 0);
        CHECK(write_text(base + "/etc/passwd", "tester:x:" + uid + ":" + uid + "::" + base + "/home:/bin/sh\n"));
        CHECK(write_text(base + "/proc/self/mountinfo", "22 1 8:1 / / rw - ext4 /dev/sda1 rw\n"));
        CHECK(::mkdir((base + "/cache").c_str(), 0700) == 0);
        CHECK(write_text(base + "/cache/a.bin", "cached bytes"));

        house::core::Registries registries{};
        CHECK(house::core::register_builtin_handlers(registries) == takt::Status::kOk);
        CHECK(registries.providers.add(std::make_unique<CacheProvider>(base)) == takt::Status::kOk);
        house::core::SessionOptions options{};
        options.roots.prefix = base;
        options.use_process_variables = false;
        house::core::SessionError error{};
        session = house::core::Session::open(std::move(registries), options, error);
        CHECK(session != nullptr);
        if (session != nullptr) {
            server = std::make_unique<house::server::Server>(
                *session, [this](const std::string_view line) { lines.emplace_back(line); }, std::string{}, cancel);
        }
    }

    /// Sends @p request; @return the lines it produced.
    [[nodiscard]] std::vector<std::string> send(const std::string& request) {
        lines.clear();
        static_cast<void>(server->handle(request));
        return lines;
    }
};

[[nodiscard]] bool has(const std::string& line, const std::string_view text) {
    return line.find(text) != std::string::npos;
}

/// @return the plan id in a plan result line.
[[nodiscard]] std::string plan_id_of(const std::string& line) {
    const std::string key{R"("plan":{"id":")"};
    const std::size_t start{line.find(key)};
    return (start == std::string::npos) ? std::string{} : line.substr(start + key.size(), 32U);
}

}  // namespace

TEST_CASE(requests_are_parsed) {
    house::server::Request request{};
    REQUIRE(house::server::parse_request(R"({"id": 7, "method": "plan", "params": {"items": ["a"]}})", request) ==
            takt::Status::kOk);
    CHECK(request.id == 7U);
    CHECK(request.method == "plan");
    CHECK(request.params == R"({"items": ["a"]})");
    REQUIRE(house::server::parse_request(R"({"id": 8, "method": "scan"})", request) == takt::Status::kOk);
    CHECK(request.params == "{}");
    CHECK(house::server::parse_request(R"({"method": "scan"})", request) == takt::Status::kInvalidArgument);
    CHECK(house::server::parse_request(R"({"id": 1})", request) == takt::Status::kInvalidArgument);
    CHECK(house::server::parse_request("not json", request) == takt::Status::kInvalidArgument);
}

TEST_CASE(server_says_hello_and_refuses_what_it_does_not_know) {
    if (::geteuid() == 0U) {
        return;
    }
    Rig rig{};
    REQUIRE(rig.server != nullptr);
    const std::string hello{rig.server->hello()};
    CHECK(has(hello, R"("type":"hello")"));
    CHECK(has(hello, R"("protocol":1)"));
    std::vector<std::string> lines{rig.send(R"({"id":2,"method":"format-disk"})")};
    REQUIRE(lines.size() == 1U);
    CHECK(has(lines[0], R"("id":2,"error":{"code":"unknown-method")"));
    lines = rig.send("garbage");
    REQUIRE(lines.size() == 1U);
    CHECK(has(lines[0], "bad-request"));
    lines = rig.send(R"({"id":3,"method":"plan","params":{"items":["no.such.item"]}})");
    CHECK(has(lines[0], "unknown-item"));
    lines = rig.send(R"({"id":4,"method":"plan","params":{"items":"test.cache"}})");
    CHECK(has(lines[0], "invalid-params"));
    CHECK(rig.server->handle(R"({"id":5,"method":"cancel","params":{"id":1}})"));
    CHECK(!rig.server->handle(R"({"id":6,"method":"shutdown"})"));
}

TEST_CASE(server_scans_with_events_then_a_result) {
    if (::geteuid() == 0U) {
        return;
    }
    Rig rig{};
    REQUIRE(rig.server != nullptr);
    const std::vector<std::string> lines{rig.send(R"({"id":1,"method":"scan","params":{"groups":["safe"]}})")};
    REQUIRE(lines.size() == 3U);
    CHECK(has(lines[0], R"("id":1,"event":"started","items":[{"id":"test.cache@tester")"));
    CHECK(has(lines[1], R"("id":1,"event":"measured","index":0)"));
    CHECK(has(lines[1], R"("id":"test.cache@tester")"));
    CHECK(has(lines[2], R"("id":1,"result":{"schema":1)"));
    CHECK(has(lines[2], R"("state":"measured")"));
    const std::vector<std::string> none{rig.send(R"({"id":2,"method":"scan","params":{"groups":["system"]}})")};
    REQUIRE(none.size() == 2U);
    CHECK(has(none[0], R"("event":"started","items":[])"));
    CHECK(has(none[1], R"("items":[])"));
}

TEST_CASE(server_cleans_only_plans_it_made_and_each_once) {
    if (::geteuid() == 0U) {
        return;
    }
    Rig rig{};
    REQUIRE(rig.server != nullptr);
    // A plan id the server never made: refused, nothing deleted.
    std::vector<std::string> lines{rig.send(R"({"id":1,"method":"clean","params":{"plan_id":"0123456789abcdef"}})")};
    CHECK(has(lines[0], "unknown-plan"));
    CHECK(exists(rig.base + "/cache/a.bin"));

    lines = rig.send(R"({"id":2,"method":"plan","params":{"items":["test.cache@tester"]}})");
    REQUIRE(lines.size() == 1U);
    const std::string id{plan_id_of(lines[0])};
    REQUIRE(id.size() == 32U);
    CHECK(exists(rig.base + "/cache"));  // planning changes nothing

    lines = rig.send(R"({"id":3,"method":"clean","params":{"plan_id":")" + id + R"("}})");
    REQUIRE(lines.size() == 3U);
    CHECK(has(lines[0], R"("id":3,"event":"item-started","item_id":"test.cache@tester")"));
    CHECK(has(lines[1], R"("id":3,"event":"cleaned")"));
    CHECK(has(lines[2], R"("id":3,"result":{"schema":1,"summary")"));
    CHECK(has(lines[2], R"("outcome":"cleaned")"));
    CHECK(!exists(rig.base + "/cache"));

    // Used once: a second clean of the same plan is refused.
    lines = rig.send(R"({"id":4,"method":"clean","params":{"plan_id":")" + id + R"("}})");
    CHECK(has(lines[0], "unknown-plan"));
}

TEST_CASE(client_reads_every_line_the_server_writes) {
    if (::geteuid() == 0U) {
        return;
    }
    using house::server::MessageKind;
    using house::server::ServerMessage;
    Rig rig{};
    REQUIRE(rig.server != nullptr);
    ServerMessage message{};
    REQUIRE(house::server::decode_server_message(rig.server->hello(), message) == takt::Status::kOk);
    CHECK(message.kind == MessageKind::kHello);
    CHECK(message.protocol == house::server::kProtocol);
    CHECK(message.uid == ::geteuid());

    // A scan, as the client writes it: started (the items), measured, the result.
    std::vector<std::string> lines{rig.send(house::server::encode_scan_request(1U, {house::core::Group::kSafe}))};
    REQUIRE(lines.size() == 3U);
    REQUIRE(house::server::decode_server_message(lines[0], message) == takt::Status::kOk);
    CHECK(message.kind == MessageKind::kEvent);
    CHECK(message.event == "started");
    CHECK(message.id == 1U);
    REQUIRE(message.items.size() == 1U);
    CHECK(message.items[0].id == "test.cache@tester");
    CHECK(message.items[0].name == "Test cache");
    CHECK(message.items[0].group == house::core::Group::kSafe);
    REQUIRE(message.items[0].paths.size() == 1U);
    CHECK(message.items[0].paths[0] == rig.base + "/cache");
    REQUIRE(house::server::decode_server_message(lines[1], message) == takt::Status::kOk);
    CHECK(message.event == "measured");
    CHECK(message.index == 0U);
    CHECK(message.measurement.state == house::core::MeasureState::kMeasured);
    CHECK(message.measurement.bytes > 0U);
    REQUIRE(house::server::decode_server_message(lines[2], message) == takt::Status::kOk);
    CHECK(message.kind == MessageKind::kResult);
    CHECK(!message.cancelled);
    CHECK(!message.has_plan);

    // A dry-run plan and its clean: nothing is deleted.
    lines = rig.send(house::server::encode_plan_request(2U, {"test.cache@tester"}, true, false));
    REQUIRE(lines.size() == 1U);
    REQUIRE(house::server::decode_server_message(lines[0], message) == takt::Status::kOk);
    REQUIRE(message.has_plan);
    CHECK(message.plan.dry_run);
    REQUIRE(message.plan.items.size() == 1U);
    CHECK(message.plan.items[0].item_id == "test.cache@tester");
    REQUIRE(message.plan.items[0].roots.size() == 1U);
    CHECK(message.plan.items[0].roots[0].path == rig.base + "/cache");
    // A snapshot is asked for, but a dry run (and a user's cache) needs none.
    lines = rig.send(house::server::encode_clean_request(3U, message.plan.id, true));
    REQUIRE(lines.size() == 3U);
    REQUIRE(house::server::decode_server_message(lines[0], message) == takt::Status::kOk);
    CHECK(message.event == "item-started");
    CHECK(message.item_id == "test.cache@tester");
    REQUIRE(house::server::decode_server_message(lines[1], message) == takt::Status::kOk);
    CHECK(message.event == "cleaned");
    REQUIRE(message.summary.items.size() == 1U);
    CHECK(message.summary.items[0].outcome == house::core::Outcome::kDryRun);
    REQUIRE(house::server::decode_server_message(lines[2], message) == takt::Status::kOk);
    CHECK(message.has_summary);
    CHECK(message.summary.dry_run);
    CHECK(exists(rig.base + "/cache/a.bin"));

    lines = rig.send(house::server::encode_clean_request(4U, "0123456789abcdef", false));
    REQUIRE(house::server::decode_server_message(lines[0], message) == takt::Status::kOk);
    CHECK(message.kind == MessageKind::kError);
    CHECK(message.error_code == "unknown-plan");
    CHECK(message.id == 4U);

    CHECK(house::server::decode_server_message("not json", message) == takt::Status::kInvalidArgument);
    CHECK(house::server::decode_server_message(R"({"id":1})", message) == takt::Status::kInvalidArgument);
    CHECK(house::server::decode_server_message(R"({"id":1,"result":{},"error":{}})", message) ==
          takt::Status::kInvalidArgument);
}
