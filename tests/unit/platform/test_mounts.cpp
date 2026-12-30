#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <vector>

#include "platform/expected.hpp"
#include "platform/mounts.hpp"
#include "platform/system_roots.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using house::platform::FsKind;
using house::platform::Mount;

// Captured from a desktop and a WSL machine, shortened, with a few hand-made cases.
constexpr const char* kMountinfo{
    "28 33 0:25 / /sys rw,nosuid,nodev,noexec,relatime shared:7 - sysfs sysfs rw\n"
    "29 33 0:26 / /proc rw,nosuid,nodev,noexec,relatime shared:13 - proc proc rw\n"
    "33 1 259:2 / / rw,relatime shared:1 - ext4 /dev/nvme0n1p2 rw,errors=remount-ro\n"
    "34 33 0:28 / /tmp rw,nosuid,nodev shared:5 - tmpfs tmpfs rw,size=1623480k\n"
    "40 33 259:1 / /boot/efi rw,relatime shared:31 - vfat /dev/nvme0n1p1 rw,fmask=0077\n"
    "41 33 7:3 / /snap/core/123 ro,nodev,relatime shared:9 - squashfs /dev/loop3 ro\n"
    "42 33 259:2 /home /srv/home\\040copy rw,relatime shared:1 - ext4 /dev/nvme0n1p2 rw\n"
    "43 33 0:50 / /mnt/c rw,noatime - 9p drvfs rw,aname=drvfs;path=C:\\\n"
    "44 33 0:51 / /net/share rw - nfs4 server:/export rw,vers=4.2\n"
    "45 33 0:52 / /run/user/1000/doc rw - fuse.portal portal rw\n"
    "46 33 0:53 / /weird rw - superfs none rw\n"
    "47 33 259:3 / /data ro,relatime - xfs /dev/sdb1 rw\n"
    "48 34 0:54 / /tmp rw - tmpfs tmpfs rw\n"
    "49 33 0:55 / /nosuper rw - ext4 /dev/sdc1\n"
    "this line is broken\n"
    "50 33 x:1 / /bad rw - ext4 /dev/x rw\n"
    "51 33 0:56 / /short rw -\n"};

[[nodiscard]] const Mount* find_point(const std::vector<Mount>& mounts, const std::string& point) {
    const Mount* found{nullptr};
    for (const Mount& mount : mounts) {
        if (mount.mount_point == point) {
            found = &mount;
        }
    }
    return found;
}

}  // namespace

TEST_CASE(mountinfo_lines_are_parsed) {
    const std::vector<Mount> mounts{house::platform::parse_mountinfo(kMountinfo)};
    CHECK(mounts.size() == 14U);  // three broken lines skipped
    const Mount* const root{find_point(mounts, "/")};
    REQUIRE(root != nullptr);
    CHECK(root->id == 33U);
    CHECK(root->parent_id == 1U);
    CHECK(root->device == makedev(259U, 2U));  // a macro on musl: never ::makedev
    CHECK(root->type == "ext4");
    CHECK(root->source == "/dev/nvme0n1p2");
    CHECK(root->kind == FsKind::kLocal);
    CHECK(!root->read_only);
    // An escaped space in the mount point, and a bind mount of a sub-folder.
    const Mount* const copy{find_point(mounts, "/srv/home copy")};
    REQUIRE(copy != nullptr);
    CHECK(copy->root == "/home");
    // Read-only through the mount options or the file system's.
    const Mount* const snap{find_point(mounts, "/snap/core/123")};
    const Mount* const data{find_point(mounts, "/data")};
    REQUIRE((snap != nullptr) && (data != nullptr));
    CHECK(snap->read_only);
    CHECK(data->read_only);
    // The super options may be missing.
    CHECK(find_point(mounts, "/nosuper") != nullptr);
}

TEST_CASE(file_system_types_are_classified) {
    using house::platform::classify_fs_type;
    CHECK(classify_fs_type("ext4") == FsKind::kLocal);
    CHECK(classify_fs_type("btrfs") == FsKind::kLocal);
    CHECK(classify_fs_type("fuseblk") == FsKind::kLocal);
    CHECK(classify_fs_type("tmpfs") == FsKind::kTemporary);
    CHECK(classify_fs_type("squashfs") == FsKind::kImage);
    CHECK(classify_fs_type("overlay") == FsKind::kOverlay);
    CHECK(classify_fs_type("nfs4") == FsKind::kNetwork);
    CHECK(classify_fs_type("fuse.sshfs") == FsKind::kNetwork);
    CHECK(classify_fs_type("9p") == FsKind::kForeign);
    CHECK(classify_fs_type("fuse.portal") == FsKind::kForeign);
    CHECK(classify_fs_type("fuse") == FsKind::kForeign);
    CHECK(classify_fs_type("proc") == FsKind::kPseudo);
    CHECK(classify_fs_type("cgroup2") == FsKind::kPseudo);
    CHECK(classify_fs_type("superfs") == FsKind::kUnknown);
    CHECK(classify_fs_type("") == FsKind::kUnknown);
}

TEST_CASE(only_local_and_temporary_file_systems_are_walkable) {
    using house::platform::is_walkable;
    CHECK(is_walkable(FsKind::kLocal));
    CHECK(is_walkable(FsKind::kTemporary));
    CHECK(!is_walkable(FsKind::kImage));
    CHECK(!is_walkable(FsKind::kOverlay));
    CHECK(!is_walkable(FsKind::kNetwork));
    CHECK(!is_walkable(FsKind::kForeign));
    CHECK(!is_walkable(FsKind::kPseudo));
    CHECK(!is_walkable(FsKind::kUnknown));
    CHECK(house::platform::to_string(FsKind::kForeign) == "foreign");
}

TEST_CASE(the_mount_of_a_path_is_the_longest_and_latest) {
    const std::vector<Mount> mounts{house::platform::parse_mountinfo(kMountinfo)};
    using house::platform::mount_of;
    REQUIRE(mount_of(mounts, "/home/ana") != nullptr);
    CHECK(mount_of(mounts, "/home/ana")->mount_point == "/");
    CHECK(mount_of(mounts, "/boot/efi/EFI")->mount_point == "/boot/efi");
    CHECK(mount_of(mounts, "/boot/efix")->mount_point == "/");
    CHECK(mount_of(mounts, "/mnt/c/Users")->kind == FsKind::kForeign);
    // Two mounts on /tmp: the later one (id 48) covers the earlier.
    CHECK(mount_of(mounts, "/tmp/x")->id == 48U);
    CHECK(mount_of(std::vector<Mount>{}, "/x") == nullptr);
}

TEST_CASE(local_file_systems_are_listed_once_each) {
    const std::vector<Mount> local{house::platform::local_file_systems(house::platform::parse_mountinfo(kMountinfo))};
    std::vector<std::string> points{};
    points.reserve(local.size());
    for (const Mount& mount : local) {
        points.push_back(mount.mount_point);
    }
    // /srv/home copy is the same device as /, mounted from a sub-folder: only / is kept.
    CHECK(points == (std::vector<std::string>{"/", "/boot/efi", "/data", "/nosuper"}));
}

TEST_CASE(mounts_are_read_from_a_fixture_tree) {
    const test::TempDirectory folder{};
    REQUIRE(::mkdir(folder.entry("proc").c_str(), 0700) == 0);
    REQUIRE(::mkdir(folder.entry("proc/self").c_str(), 0700) == 0);
    std::FILE* const stream{std::fopen(folder.entry("proc/self/mountinfo").c_str(), "w")};
    REQUIRE(stream != nullptr);
    CHECK(std::fputs(kMountinfo, stream) >= 0);
    CHECK(std::fclose(stream) == 0);
    const house::platform::SystemRoots roots{folder.path()};
    const house::Expected<std::vector<Mount>> mounts{house::platform::read_mounts(roots)};
    REQUIRE(mounts.has_value());
    CHECK(mounts.value().size() == 14U);
    CHECK(!house::platform::is_wsl(roots));
    CHECK(house::platform::read_mounts(house::platform::SystemRoots{folder.entry("none")}).status() ==
          takt::Status::kNotFound);
}

TEST_CASE(wsl_is_recognised_from_the_kernel_version) {
    const test::TempDirectory folder{};
    REQUIRE(::mkdir(folder.entry("proc").c_str(), 0700) == 0);
    std::FILE* const stream{std::fopen(folder.entry("proc/version").c_str(), "w")};
    REQUIRE(stream != nullptr);
    CHECK(std::fputs("Linux version 5.15.153.1-microsoft-standard-WSL2 (gcc)\n", stream) >= 0);
    CHECK(std::fclose(stream) == 0);
    CHECK(house::platform::is_wsl(house::platform::SystemRoots{folder.path()}));
}

TEST_CASE(the_real_system_has_a_root_mount_and_space) {
    const house::Expected<std::vector<Mount>> mounts{house::platform::read_mounts(house::platform::SystemRoots{})};
    REQUIRE(mounts.has_value());
    CHECK(house::platform::mount_of(mounts.value(), "/") != nullptr);
    const takt::Result<house::platform::Space> space{house::platform::space_of("/")};
    REQUIRE(space.has_value());
    CHECK(space.value().total > 0U);
    CHECK(space.value().free >= space.value().available);
    CHECK(house::platform::space_of("/does/not/exist").status() == takt::Status::kSystemError);
    const takt::Result<std::uint64_t> device{house::platform::device_of("/proc")};
    REQUIRE(device.has_value());
    CHECK(house::platform::device_of("/does/not/exist").status() == takt::Status::kNotFound);
}
