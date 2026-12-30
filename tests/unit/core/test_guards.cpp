// The engine's guards: what may never be deleted, whatever an item says.

#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <utility>
#include <vector>

#include "core/guards/guards.hpp"
#include "platform/environment.hpp"
#include "platform/fs_delete.hpp"
#include "platform/mounts.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::GuardDecision;
using house::core::GuardInputs;
using house::core::Guards;
using house::core::RootAction;
using house::core::SkipReason;
using house::platform::FsKind;
using house::platform::Mount;

namespace {

[[nodiscard]] Mount mount_at(std::string point, std::string type, const FsKind kind) {
    Mount mount{};
    mount.mount_point = std::move(point);
    mount.type = std::move(type);
    mount.kind = kind;
    mount.root = "/";
    return mount;
}

[[nodiscard]] GuardInputs machine() {
    GuardInputs inputs{};
    inputs.mounts.push_back(mount_at("/", "ext4", FsKind::kLocal));
    inputs.mounts.push_back(mount_at("/proc", "proc", FsKind::kPseudo));
    inputs.mounts.push_back(mount_at("/home/ana/mnt/usb", "vfat", FsKind::kLocal));
    inputs.mounts.push_back(mount_at("/home/ana/nfs", "nfs4", FsKind::kNetwork));

    house::platform::Account ana{};
    ana.name = "ana";
    ana.uid = 1000U;
    ana.home = "/home/ana";
    house::platform::Account service{};
    service.name = "cacheservice";
    service.uid = 120U;
    service.home = "/var/cache/cacheservice";
    inputs.accounts = {ana, service};

    house::Expected<house::platform::UserEnvironment> environment{house::platform::make_user_environment(
        "ana", "/home/ana", house::platform::Variables{},
        "XDG_DOWNLOAD_DIR=\"$HOME/Downloads\"\nXDG_DESKTOP_DIR=\"$HOME/Desktop\"\n")};
    CHECK(environment.has_value());
    house::core::TargetUser user{};
    user.account = ana;
    user.environment = environment.take();
    inputs.users.push_back(std::move(user));

    inputs.policy.protected_paths = {"/home/ana/projects/keep", "/home/*/secret"};
    CHECK(inputs.exclusions.add_path("/home/ana/.cache/keepme"));
    return inputs;
}

[[nodiscard]] bool allowed(const Guards& guards, const std::string& path,
                           const RootAction action = RootAction::kDelete) {
    return guards.check_path(path, action).allowed;
}

[[nodiscard]] SkipReason reason(const Guards& guards, const std::string& path,
                                const RootAction action = RootAction::kDelete) {
    const GuardDecision decision{guards.check_path(path, action)};
    CHECK(!decision.allowed);
    return decision.reason;
}

}  // namespace

TEST_CASE(guards_refuse_the_system_layout) {
    const Guards guards{machine()};
    for (const char* const path : {"/",
                                   "/home",
                                   "/tmp",
                                   "/data",
                                   "/root",
                                   "/etc/passwd",
                                   "/etc/housewerk",
                                   "/usr/share/doc",
                                   "/boot/vmlinuz",
                                   "/dev/shm/x",
                                   "/snap/core/1",
                                   "/var/cache",
                                   "/var/log",
                                   "/var/tmp",
                                   "/var/lib/mysql",
                                   "/var/lib/dpkg/status",
                                   "/var/lib/docker/overlay2/x",
                                   "/var/log/journal/abc/system.journal",
                                   "/opt/app",
                                   "/srv/www",
                                   "/mnt/disk",
                                   "/media/usb",
                                   "/run/user"}) {
        CHECK(reason(guards, path) == SkipReason::kProtected);
    }
    for (const char* const path :
         {"/tmp/x", "/var/tmp/old", "/var/cache/apt/archives", "/var/log/syslog.1", "/var/lib/apt/lists",
          "/var/lib/systemd/coredump", "/opt/app/cache", "/var/crash/core.1"}) {
        CHECK(allowed(guards, path));
    }
}

TEST_CASE(guards_protect_homes_xdg_folders_and_user_folders) {
    const Guards guards{machine()};
    CHECK(reason(guards, "/home/ana") == SkipReason::kProtected);
    CHECK(reason(guards, "/home/ana", RootAction::kDeleteContents) == SkipReason::kProtected);
    CHECK(reason(guards, "/home/ana/.cache") == SkipReason::kProtected);
    CHECK(reason(guards, "/home/ana/.cache", RootAction::kDeleteContents) == SkipReason::kTooBroad);
    CHECK(reason(guards, "/home/ana/.config", RootAction::kDeleteContents) == SkipReason::kTooBroad);
    CHECK(reason(guards, "/home/ana/.local") == SkipReason::kProtected);
    CHECK(reason(guards, "/home/ana/.local/share") == SkipReason::kProtected);
    CHECK(reason(guards, "/home/ana/.local/state") == SkipReason::kProtected);
    CHECK(reason(guards, "/home/ana/Downloads") == SkipReason::kProtected);
    CHECK(reason(guards, "/home/ana/Desktop", RootAction::kDeleteContents) == SkipReason::kTooBroad);
    // A service's home elsewhere: itself protected, what is inside not.
    CHECK(reason(guards, "/var/cache/cacheservice") == SkipReason::kProtected);
    CHECK(allowed(guards, "/var/cache/cacheservice/tmp"));
    // Named entries inside them are what items clean.
    CHECK(allowed(guards, "/home/ana/.cache/thumbnails", RootAction::kDeleteContents));
    CHECK(allowed(guards, "/home/ana/.cache/pip"));
    CHECK(allowed(guards, "/home/ana/.local/share/Trash/files", RootAction::kDeleteContents));
    CHECK(allowed(guards, "/home/ana/Downloads/old.iso"));
}

TEST_CASE(guards_protect_mount_points_and_refuse_foreign_file_systems) {
    const Guards guards{machine()};
    CHECK(reason(guards, "/home/ana/mnt/usb") == SkipReason::kProtected);
    CHECK(reason(guards, "/home/ana/mnt") == SkipReason::kProtected);
    CHECK(allowed(guards, "/home/ana/mnt/usb/DCIM"));
    CHECK(reason(guards, "/home/ana/nfs/file") == SkipReason::kForeignFs);

    GuardInputs nothing_mounted{machine()};
    nothing_mounted.mounts.clear();
    const Guards blind{std::move(nothing_mounted)};
    CHECK(reason(blind, "/home/ana/.cache/pip") == SkipReason::kForeignFs);

    // Inside a container the root is an overlay, which is cleanable there; an overlay elsewhere is not.
    GuardInputs container{machine()};
    container.mounts = {mount_at("/", "overlay", FsKind::kOverlay),
                        mount_at("/home/ana/layer", "overlay", FsKind::kOverlay)};
    const Guards in_container{std::move(container)};
    CHECK(allowed(in_container, "/home/ana/.cache/pip"));
    CHECK(reason(in_container, "/home/ana/layer/x") == SkipReason::kForeignFs);
}

TEST_CASE(guards_apply_the_policy_at_below_and_above) {
    const Guards guards{machine()};
    CHECK(reason(guards, "/home/ana/projects/keep") == SkipReason::kPolicy);
    CHECK(reason(guards, "/home/ana/projects/keep/build") == SkipReason::kPolicy);
    CHECK(reason(guards, "/home/ana/projects") == SkipReason::kPolicy);
    CHECK(allowed(guards, "/home/ana/projects/other/build"));
    CHECK(reason(guards, "/home/ana/secret/x") == SkipReason::kPolicy);
}

TEST_CASE(guards_apply_the_exclusions) {
    const Guards guards{machine()};
    CHECK(reason(guards, "/home/ana/.cache/keepme") == SkipReason::kExcluded);
    CHECK(reason(guards, "/home/ana/.cache/keepme/inner") == SkipReason::kExcluded);
    CHECK(allowed(guards, "/home/ana/.cache/keepme2"));
}

TEST_CASE(guards_refuse_paths_that_are_not_normalized) {
    const Guards guards{machine()};
    CHECK(reason(guards, "relative/x") == SkipReason::kUnsafePath);
    CHECK(reason(guards, "/home/ana/.cache//pip") == SkipReason::kUnsafePath);
    CHECK(reason(guards, "/home/ana/.cache/pip/") == SkipReason::kUnsafePath);
    CHECK(reason(guards, "/home/ana/../../etc") == SkipReason::kUnsafePath);
}

TEST_CASE(guards_check_the_real_path_too) {
    const test::TempDirectory folder{};
    const house::Expected<std::string> probe{house::platform::real_path_of(folder.path() + "/x")};
    REQUIRE(probe.has_value());
    const std::string base{probe.value().substr(0U, probe.value().size() - 2U)};
    REQUIRE(::mkdir((base + "/precious").c_str(), 0700) == 0);
    REQUIRE(::mkdir((base + "/cache").c_str(), 0700) == 0);
    REQUIRE(::symlink("precious", (base + "/innocent").c_str()) == 0);

    GuardInputs inputs{};
    inputs.mounts.push_back(mount_at("/", "ext4", FsKind::kLocal));
    inputs.policy.protected_paths = {base + "/precious"};
    const Guards guards{std::move(inputs)};

    CHECK(guards.check_root(base + "/cache/x", RootAction::kDelete).allowed);
    // The spelled path looks harmless; its folder is a link into the protected one.
    CHECK(guards.check_path(base + "/innocent/file", RootAction::kDelete).allowed);
    const GuardDecision through{guards.check_root(base + "/innocent/file", RootAction::kDelete)};
    CHECK(!through.allowed);
    CHECK(through.reason == SkipReason::kPolicy);
    CHECK(through.detail.find("through a link") != std::string::npos);
    // The link itself, as the last component, is deleted as a link: allowed.
    CHECK(guards.check_root(base + "/innocent", RootAction::kDelete).allowed);

    const GuardDecision gone{guards.check_root(base + "/missing/file", RootAction::kDelete)};
    CHECK(!gone.allowed);
    CHECK(gone.reason == SkipReason::kGone);
}
