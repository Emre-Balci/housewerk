// A session over a fixture system: passwd, mountinfo and the user's files in the test's own temporary folder.

#include <sys/stat.h>
#include <unistd.h>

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
#include "takt/core/status.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::Registries;
using house::core::Session;
using house::core::SessionError;
using house::core::SessionOptions;

namespace {

[[nodiscard]] bool write_text(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

[[nodiscard]] bool make_folders(const std::string& base, const std::vector<std::string>& folders) {
    bool ok{true};
    for (const std::string& folder : folders) {
        ok = ok && (::mkdir((base + folder).c_str(), 0700) == 0);
    }
    return ok;
}

/// One user item and one system item.
class FixedProvider final : public house::core::ItemProvider {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "fixed";
    }
    void provide(const house::core::CatalogContext& context, house::core::ItemSink& sink) const override {
        for (const house::core::TargetUser& user : context.users) {
            house::core::ItemOwner owner{};
            owner.user = user.account.name;
            owner.uid = user.account.uid;
            owner.home = user.environment.home;
            sink.add(house::core::ItemBuilder{"user.cache.thing", "Thing", house::core::Group::kSafe}
                         .action("delete")
                         .path("~/.cache/thing")
                         .owned_by(std::move(owner))
                         .take());
        }
        sink.add(house::core::ItemBuilder{"system.thing", "System thing", house::core::Group::kSystem}
                     .action("delete")
                     .path("/var/tmp/thing")
                     .take());
    }
};

/// The fixture: <base>/etc/passwd with this process's account as "tester", home <base>/home/tester, and a mountinfo
/// with one local file system at "/".
struct Fixture final {
    test::TempDirectory folder;
    std::string base;
    std::string home;
    bool ok{false};

    Fixture() {
        const house::Expected<std::string> real{house::platform::real_path_of(folder.path() + "/x")};
        CHECK(real.has_value());
        base = real.value().substr(0U, real.value().size() - 2U);
        home = base + "/home/tester";
        const std::string uid{std::to_string(::getuid())};
        const std::string gid{std::to_string(::getgid())};
        ok = make_folders(base, {"/etc", "/proc", "/proc/self", "/home", "/home/tester", "/home/tester/.config",
                                 "/home/tester/.config/housewerk"}) &&
             write_text(base + "/etc/passwd", "root:x:0:0:root:/root:/bin/bash\ntester:x:" + uid + ":" + gid +
                                                  "::" + home + ":/bin/bash\n") &&
             write_text(base + "/proc/self/mountinfo", "22 1 8:1 / / rw,relatime shared:1 - ext4 /dev/sda1 rw\n");
    }

    [[nodiscard]] SessionOptions options() const {
        SessionOptions options{};
        options.roots.prefix = base;
        options.use_process_variables = false;
        return options;
    }

    [[nodiscard]] static Registries registries() {
        Registries registries{};
        CHECK(house::core::register_builtin_handlers(registries) == takt::Status::kOk);
        CHECK(registries.providers.add(std::make_unique<FixedProvider>()) == takt::Status::kOk);
        return registries;
    }
};

}  // namespace

TEST_CASE(session_opens_for_the_running_account) {
    if (::geteuid() == 0U) {
        return;  // as root the run's account would be the invoker's; this fixture describes a user's run
    }
    const Fixture fixture{};
    REQUIRE(fixture.ok);
    SessionError error{};
    const std::unique_ptr<Session> session{Session::open(Fixture::registries(), fixture.options(), error)};
    REQUIRE(session != nullptr);
    REQUIRE(session->catalog().users.size() == 1U);
    CHECK(session->catalog().users[0].account.name == "tester");
    CHECK(session->catalog().users[0].environment.cache_home == fixture.home + "/.cache");
    CHECK(session->catalog().mounts.size() == 1U);
    CHECK(session->locations().config_dir == fixture.home + "/.config/housewerk");
    REQUIRE(session->items().size() == 2U);
    CHECK(session->find_item("user.cache.thing@tester") == 0U);
    CHECK(session->find_item("system.thing") == 1U);
    CHECK(session->find_item("missing") == session->items().size());
    CHECK(session->issues().empty());
    const house::core::EngineContext context{session->engine_context(nullptr)};
    CHECK(context.catalog == &session->catalog());
    CHECK(context.now_unix > 0);
}

TEST_CASE(session_reads_the_users_exclusions_and_custom_items) {
    if (::geteuid() == 0U) {
        return;
    }
    const Fixture fixture{};
    REQUIRE(fixture.ok);
    REQUIRE(
        write_text(fixture.home + "/.config/housewerk/exclusions.txt", "item:system.thing\n~/keep\nnot absolute\n"));
    REQUIRE(write_text(fixture.home + "/.config/housewerk/custom-items.json",
                       R"({"items": [
                           {"id": "custom.build", "name": "Build", "group": "developer", "action": "delete",
                            "paths": ["~/src/app/build"]},
                           {"id": "no.prefix", "name": "Bad", "group": "safe", "action": "delete", "paths": ["~/a/b"]}
                       ]})"));
    SessionError error{};
    const std::unique_ptr<Session> session{Session::open(Fixture::registries(), fixture.options(), error)};
    REQUIRE(session != nullptr);
    CHECK(session->find_item("system.thing") == session->items().size());
    CHECK(session->find_item("custom.build@tester") < session->items().size());
    CHECK(!session->guards().check_path(fixture.home + "/keep/x", house::core::RootAction::kDelete).allowed);
    // The ignored exclusion line and the custom item without the prefix are reported.
    CHECK(session->issues().size() == 2U);
}

TEST_CASE(session_refuses_what_it_cannot_do) {
    if (::geteuid() == 0U) {
        return;
    }
    const Fixture fixture{};
    REQUIRE(fixture.ok);
    SessionError error{};
    SessionOptions all{fixture.options()};
    all.all_users = true;
    CHECK(Session::open(Fixture::registries(), all, error) == nullptr);
    CHECK(error.status == takt::Status::kPermissionDenied);

    SessionOptions other{fixture.options()};
    other.users = {"root"};
    CHECK(Session::open(Fixture::registries(), other, error) == nullptr);
    CHECK(error.status == takt::Status::kPermissionDenied);

    SessionOptions self{fixture.options()};
    self.users = {"tester"};
    CHECK(Session::open(Fixture::registries(), self, error) != nullptr);

    REQUIRE(::mkdir((fixture.base + "/etc/housewerk").c_str(), 0700) == 0);
    REQUIRE(write_text(fixture.base + "/etc/housewerk/policy.json", "{}"));
    REQUIRE(::chmod((fixture.base + "/etc/housewerk/policy.json").c_str(), 0666) == 0);
    CHECK(Session::open(Fixture::registries(), fixture.options(), error) == nullptr);
    CHECK(error.status == takt::Status::kPermissionDenied);
    CHECK(error.message.find("policy") != std::string::npos);

    // A folder only root may enter (made 0700 by a root run of an older Housewerk): refused, and the message says how
    // to fix it; the policy is never taken as absent.
    REQUIRE(::chmod((fixture.base + "/etc/housewerk").c_str(), 0) == 0);
    if (::geteuid() != 0U) {
        CHECK(Session::open(Fixture::registries(), fixture.options(), error) == nullptr);
        CHECK(error.message.find("sudo chmod 755 /etc/housewerk") != std::string::npos);
    }
    REQUIRE(::chmod((fixture.base + "/etc/housewerk").c_str(), 0700) == 0);
}
