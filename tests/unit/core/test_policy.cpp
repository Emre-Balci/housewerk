#include <sys/stat.h>

#include <cstdio>
#include <string>
#include <vector>

#include "core/guards/policy.hpp"
#include "core/model/item_builder.hpp"
#include "platform/system_roots.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::Group;
using house::core::Item;
using house::core::ItemBuilder;
using house::core::Policy;

namespace {

[[nodiscard]] takt::Status parse(const char* const json) {
    Policy policy{};
    policy.protected_paths = {"/unchanged"};
    const takt::Status status{house::core::parse_policy(json, policy)};
    // A refused file leaves the policy as it was.
    CHECK(takt::is_ok(status) || (policy.protected_paths == (std::vector<std::string>{"/unchanged"})));
    return status;
}

[[nodiscard]] Item item_of(const std::string& id, const Group group) {
    return ItemBuilder{id, id, group}.action("delete").probe("size").take();
}

}  // namespace

TEST_CASE(policy_defaults) {
    const Policy policy{};
    for (const Group group : house::core::kAllGroups) {
        CHECK(policy.allows_group(group));
    }
    CHECK(policy.allows_unattended(item_of("user.cache.a", Group::kSafe)));
    CHECK(policy.allows_unattended(item_of("dev.b", Group::kDeveloper)));
    CHECK(!policy.allows_unattended(item_of("user.downloads", Group::kPersonal)));
    CHECK(!policy.allows_unattended(item_of("system.journal", Group::kSystem)));
    CHECK(!policy.allows_unattended(item_of("packages.apt.x", Group::kPackages)));
}

TEST_CASE(policy_parses_every_member_and_ignores_unknown_ones) {
    Policy policy{};
    REQUIRE(house::core::parse_policy(R"({
        "schema": 1,
        "protected": ["/srv/data/", "/opt/*/state"],
        "allowed_groups": ["safe", "developer", "system", "packages"],
        "unattended_groups": ["safe"],
        "unattended_items": ["system.journal", "system.apt.cache@distro", "packages.apt.foo"],
        "future": {"anything": [1, 2]}
    })",
                                      policy) == takt::Status::kOk);
    CHECK(policy.protected_paths == (std::vector<std::string>{"/srv/data", "/opt/*/state"}));
    CHECK(!policy.allows_group(Group::kPersonal));
    CHECK(policy.allows_group(Group::kPackages));
    CHECK(policy.allows_unattended(item_of("user.cache.a", Group::kSafe)));
    CHECK(!policy.allows_unattended(item_of("dev.b", Group::kDeveloper)));
    // Items by base id or by exact id.
    CHECK(policy.allows_unattended(item_of("system.journal@distro", Group::kSystem)));
    CHECK(policy.allows_unattended(item_of("system.apt.cache@distro", Group::kSystem)));
    CHECK(!policy.allows_unattended(item_of("system.apt.cache@other", Group::kSystem)));
    // Packages never, even listed.
    CHECK(!policy.allows_unattended(item_of("packages.apt.foo", Group::kPackages)));
    // A group the machine does not allow at all, even listed as an item.
    CHECK(!policy.allows_unattended(item_of("user.downloads", Group::kPersonal)));
}

TEST_CASE(policy_refusals) {
    CHECK(parse("") == takt::Status::kInvalidArgument);
    CHECK(parse("[]") == takt::Status::kInvalidArgument);
    CHECK(parse(R"({"schema": 2})") == takt::Status::kNotSupported);
    CHECK(parse(R"({"protected": ["relative"]})") == takt::Status::kInvalidArgument);
    CHECK(parse(R"({"protected": ["/a/../etc"]})") == takt::Status::kInvalidArgument);
    CHECK(parse(R"({"allowed_groups": ["everything"]})") == takt::Status::kInvalidArgument);
    CHECK(parse(R"({"unattended_groups": ["packages"]})") == takt::Status::kInvalidArgument);
    CHECK(parse(R"({"unattended_groups": ["system"]})") == takt::Status::kInvalidArgument);
    CHECK(parse(R"({"unattended_items": ["Bad Id"]})") == takt::Status::kInvalidArgument);
    CHECK(parse(R"({"protected": "/srv"})") == takt::Status::kInvalidArgument);
    CHECK(parse(R"({} extra)") == takt::Status::kInvalidArgument);
}

TEST_CASE(policy_file_missing_is_the_default_and_an_untrusted_one_is_refused) {
    const test::TempDirectory folder{};
    house::platform::SystemRoots roots{};
    roots.prefix = folder.path();
    Policy missing{};
    missing.unattended_groups.clear();
    REQUIRE(house::core::read_policy(roots, missing) == takt::Status::kOk);
    CHECK(missing.unattended_groups == (std::vector<Group>{Group::kSafe, Group::kDeveloper}));

    REQUIRE(::mkdir((folder.path() + "/etc").c_str(), 0700) == 0);
    REQUIRE(::mkdir((folder.path() + "/etc/housewerk").c_str(), 0700) == 0);
    const std::string file{folder.path() + "/etc/housewerk/policy.json"};
    std::FILE* const stream{std::fopen(file.c_str(), "w")};
    REQUIRE(stream != nullptr);
    CHECK(std::fputs(R"({"allowed_groups": ["safe"]})", stream) >= 0);
    CHECK(std::fclose(stream) == 0);
    // Writable by others: refused even when the tests run as root (CI's root step), where the file is root's.
    REQUIRE(::chmod(file.c_str(), 0666) == 0);
    Policy refused{};
    CHECK(house::core::read_policy(roots, refused) == takt::Status::kPermissionDenied);
}
