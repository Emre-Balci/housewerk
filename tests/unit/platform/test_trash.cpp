// The freedesktop.org trash: the choice of a trash (pure), and moving files into one, on real files in the test's own
// temporary folder (AGENTS.md: tests never touch anything else, least of all the real trash).

#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "platform/fs_delete.hpp"
#include "platform/mounts.hpp"
#include "platform/trash.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using house::platform::DeleteTarget;
using house::platform::Mount;
using house::platform::TrashChoice;
using house::platform::TrashLocation;

constexpr std::int64_t kWhen{1700000000};

[[nodiscard]] bool make_folder(const std::string& path) {
    return ::mkdir(path.c_str(), 0700) == 0;
}

[[nodiscard]] bool make_file(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

[[nodiscard]] std::string read_file(const std::string& path) {
    std::string text{};
    std::FILE* const stream{std::fopen(path.c_str(), "r")};
    if (stream != nullptr) {
        int letter{std::fgetc(stream)};
        while (letter != EOF) {
            text += static_cast<char>(letter);
            letter = std::fgetc(stream);
        }
        static_cast<void>(std::fclose(stream));
    }
    return text;
}

[[nodiscard]] bool exists(const std::string& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

[[nodiscard]] bool is_link(const std::string& path) {
    struct stat info{};
    return (::lstat(path.c_str(), &info) == 0) && S_ISLNK(info.st_mode);
}

[[nodiscard]] unsigned mode_of(const std::string& path) {
    struct stat info{};
    return (::lstat(path.c_str(), &info) == 0) ? (info.st_mode & 07777U) : 0U;
}

[[nodiscard]] DeleteTarget target_of(const std::string& path) {
    DeleteTarget target{};
    target.path = path;
    const takt::Result<house::platform::PathIdentity> identity{house::platform::identify_path(path)};
    CHECK(identity.has_value());
    target.identity = identity.value_or(house::platform::PathIdentity{});
    return target;
}

/// The real path of the test's temporary folder.
struct Sandbox final {
    test::TempDirectory folder;
    std::string base;

    Sandbox() {
        const house::Expected<std::string> real{house::platform::real_path_of(folder.path() + "/x")};
        CHECK(real.has_value());
        base = real.value().substr(0U, real.value().size() - 2U);
    }
};

[[nodiscard]] Mount mount(const std::uint64_t device, std::string point, const house::platform::FsKind kind) {
    Mount made{};
    made.device = device;
    made.mount_point = std::move(point);
    made.kind = kind;
    made.root = "/";
    return made;
}

[[nodiscard]] TrashLocation home_trash_of(const std::string& base) {
    TrashLocation location{};
    location.folder = base + "/home/.local/share/Trash";
    location.uid = ::getuid();
    return location;
}

}  // namespace

TEST_CASE(choose_trash_prefers_the_home_trash_on_its_own_file_system) {
    const std::vector<Mount> mounts{mount(1U, "/", house::platform::FsKind::kLocal),
                                    mount(2U, "/mnt/data", house::platform::FsKind::kLocal)};
    TrashChoice choice{};
    choice.root_path = "/home/u/file";
    choice.root_device = 1U;
    choice.home_trash = "/home/u/.local/share/Trash";
    choice.home_device = 1U;
    choice.uid = 1000U;
    const auto never = [](std::string_view) { return false; };
    const house::Expected<TrashLocation> home{house::platform::choose_trash(choice, mounts, never)};
    REQUIRE(home.has_value());
    CHECK(home.value().folder == "/home/u/.local/share/Trash");
    CHECK(home.value().topdir.empty());
    CHECK(!home.value().shared);
}

TEST_CASE(choose_trash_uses_the_top_directory_of_another_mount) {
    const std::vector<Mount> mounts{mount(1U, "/", house::platform::FsKind::kLocal),
                                    mount(2U, "/mnt/data", house::platform::FsKind::kLocal),
                                    mount(3U, "/mnt/usb", house::platform::FsKind::kTemporary)};
    TrashChoice choice{};
    choice.root_path = "/mnt/data/projects/old";
    choice.root_device = 2U;
    choice.home_trash = "/home/u/.local/share/Trash";
    choice.home_device = 1U;
    choice.uid = 1000U;
    const auto never = [](std::string_view) { return false; };
    const house::Expected<TrashLocation> own{house::platform::choose_trash(choice, mounts, never)};
    REQUIRE(own.has_value());
    CHECK(own.value().folder == "/mnt/data/.Trash-1000");
    CHECK(own.value().topdir == "/mnt/data");
    CHECK(!own.value().shared);
    CHECK(own.value().uid == 1000U);

    std::string asked{};
    const auto usable = [&asked](const std::string_view topdir) {
        asked = std::string{topdir};
        return true;
    };
    const house::Expected<TrashLocation> shared{house::platform::choose_trash(choice, mounts, usable)};
    REQUIRE(shared.has_value());
    CHECK(asked == "/mnt/data");
    CHECK(shared.value().folder == "/mnt/data/.Trash/1000");
    CHECK(shared.value().shared);

    // A mount whose top is "/" (no home trash known): $topdir/.Trash-$uid at the root.
    TrashChoice no_home{};
    no_home.root_path = "/opt/x";
    no_home.root_device = 1U;
    no_home.uid = 7U;
    const house::Expected<TrashLocation> at_root{house::platform::choose_trash(no_home, mounts, never)};
    REQUIRE(at_root.has_value());
    CHECK(at_root.value().folder == "/.Trash-7");
}

TEST_CASE(choose_trash_gives_none_where_files_are_not_walked_or_unknown) {
    const std::vector<Mount> mounts{mount(1U, "/", house::platform::FsKind::kLocal),
                                    mount(5U, "/mnt/share", house::platform::FsKind::kNetwork),
                                    mount(6U, "/snap/core", house::platform::FsKind::kImage)};
    const auto never = [](std::string_view) { return false; };
    TrashChoice choice{};
    choice.home_trash = "/home/u/.local/share/Trash";
    choice.home_device = 1U;
    choice.uid = 1000U;
    choice.root_path = "/mnt/share/file";
    choice.root_device = 5U;
    CHECK(house::platform::choose_trash(choice, mounts, never).status() == takt::Status::kNotSupported);
    choice.root_path = "/snap/core/file";
    choice.root_device = 6U;
    CHECK(house::platform::choose_trash(choice, mounts, never).status() == takt::Status::kNotSupported);
    // The file's device is not the one the mount list says (a stale list): no trash is guessed.
    choice.root_path = "/opt/file";
    choice.root_device = 9U;
    CHECK(house::platform::choose_trash(choice, mounts, never).status() == takt::Status::kNotSupported);
    // No mounts known at all, and another file system than the home's.
    CHECK(house::platform::choose_trash(choice, std::vector<Mount>{}, never).status() == takt::Status::kNotSupported);
}

TEST_CASE(trash_info_text_is_percent_encoded_and_dated) {
    CHECK(house::platform::percent_encode_path("/a b/c%d/\xC3\xA9.txt") == "/a%20b/c%25d/%C3%A9.txt");
    CHECK(house::platform::percent_encode_path("/plain-name_1.~x") == "/plain-name_1.~x");
    const std::string text{house::platform::make_trash_info("/home/u/my file", kWhen)};
    const std::string head{"[Trash Info]\nPath=/home/u/my%20file\nDeletionDate=2023-11-1"};
    CHECK(text.compare(0U, head.size(), head) == 0);  // 14 or 15 November 2023, whatever the time zone
    CHECK(text.size() == head.size() + std::string{"4T00:00:00\n"}.size());
    CHECK(text[text.size() - 1U] == '\n');
    CHECK(text[text.size() - 10U] == 'T');
}

TEST_CASE(shared_trash_needs_a_real_folder_with_the_sticky_bit) {
    const Sandbox sandbox{};
    REQUIRE(make_folder(sandbox.base + "/top"));
    CHECK(!house::platform::shared_trash_usable(sandbox.base + "/top"));  // no .Trash
    REQUIRE(make_folder(sandbox.base + "/top/.Trash"));
    CHECK(!house::platform::shared_trash_usable(sandbox.base + "/top"));  // no sticky bit
    REQUIRE(::chmod((sandbox.base + "/top/.Trash").c_str(), 01777) == 0);
    CHECK(house::platform::shared_trash_usable(sandbox.base + "/top"));
    REQUIRE(make_folder(sandbox.base + "/other"));
    REQUIRE(::symlink((sandbox.base + "/top/.Trash").c_str(), (sandbox.base + "/other/.Trash").c_str()) == 0);
    CHECK(!house::platform::shared_trash_usable(sandbox.base + "/other"));  // a link to a good one
}

TEST_CASE(move_to_trash_moves_a_file_and_a_folder_with_their_info) {
    const Sandbox sandbox{};
    REQUIRE(make_folder(sandbox.base + "/home"));
    REQUIRE(make_file(sandbox.base + "/home/my doc.txt", "hello"));
    REQUIRE(make_folder(sandbox.base + "/home/proj"));
    REQUIRE(make_file(sandbox.base + "/home/proj/inner.txt", "inside"));
    const TrashLocation trash{home_trash_of(sandbox.base)};

    std::string name{};
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/home/my doc.txt"), trash, kWhen, name) ==
          takt::Status::kOk);
    CHECK(name == "my doc.txt");
    CHECK(!exists(sandbox.base + "/home/my doc.txt"));
    CHECK(read_file(trash.folder + "/files/my doc.txt") == "hello");
    CHECK(read_file(trash.folder + "/info/my doc.txt.trashinfo") ==
          house::platform::make_trash_info(sandbox.base + "/home/my doc.txt", kWhen));
    CHECK(
        read_file(trash.folder + "/info/my doc.txt.trashinfo").find("Path=" + sandbox.base + "/home/my%20doc.txt\n") !=
        std::string::npos);
    CHECK(mode_of(trash.folder) == 0700U);
    CHECK(mode_of(trash.folder + "/files") == 0700U);
    CHECK(mode_of(trash.folder + "/info") == 0700U);
    CHECK(mode_of(trash.folder + "/info/my doc.txt.trashinfo") == 0600U);

    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/home/proj"), trash, kWhen, name) ==
          takt::Status::kOk);
    CHECK(name == "proj");
    CHECK(!exists(sandbox.base + "/home/proj"));
    CHECK(read_file(trash.folder + "/files/proj/inner.txt") == "inside");
    CHECK(exists(trash.folder + "/info/proj.trashinfo"));
}

TEST_CASE(move_to_trash_picks_a_free_name_when_the_name_is_taken) {
    const Sandbox sandbox{};
    REQUIRE(make_folder(sandbox.base + "/home"));
    const TrashLocation trash{home_trash_of(sandbox.base)};
    std::string name{};
    for (int round{1}; round <= 3; ++round) {
        REQUIRE(make_file(sandbox.base + "/home/same.txt", "version " + std::to_string(round)));
        CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/home/same.txt"), trash, kWhen, name) ==
              takt::Status::kOk);
        CHECK(name == ((round == 1) ? std::string{"same.txt"} : ("same.txt." + std::to_string(round))));
    }
    CHECK(read_file(trash.folder + "/files/same.txt") == "version 1");
    CHECK(read_file(trash.folder + "/files/same.txt.2") == "version 2");
    CHECK(read_file(trash.folder + "/files/same.txt.3") == "version 3");
    CHECK(exists(trash.folder + "/info/same.txt.3.trashinfo"));

    // An orphan in files/ (no .trashinfo) is not replaced either.
    REQUIRE(make_file(trash.folder + "/files/orphan", "keep me"));
    REQUIRE(make_file(sandbox.base + "/home/orphan", "new"));
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/home/orphan"), trash, kWhen, name) ==
          takt::Status::kOk);
    CHECK(name == "orphan.2");
    CHECK(read_file(trash.folder + "/files/orphan") == "keep me");
}

TEST_CASE(move_to_trash_leaves_a_root_that_was_replaced_or_is_gone) {
    const Sandbox sandbox{};
    REQUIRE(make_folder(sandbox.base + "/home"));
    const TrashLocation trash{home_trash_of(sandbox.base)};
    REQUIRE(make_file(sandbox.base + "/home/old.txt", "old"));
    const DeleteTarget planned{target_of(sandbox.base + "/home/old.txt")};
    REQUIRE(::unlink((sandbox.base + "/home/old.txt").c_str()) == 0);
    REQUIRE(make_file(sandbox.base + "/home/old.txt", "newer"));

    std::string name{};
    CHECK(house::platform::move_to_trash(planned, trash, kWhen, name) == takt::Status::kAlreadyExists);
    CHECK(name.empty());
    CHECK(read_file(sandbox.base + "/home/old.txt") == "newer");
    CHECK(!exists(trash.folder + "/files/old.txt"));
    CHECK(!exists(trash.folder + "/info/old.txt.trashinfo"));

    REQUIRE(::unlink((sandbox.base + "/home/old.txt").c_str()) == 0);
    CHECK(house::platform::move_to_trash(planned, trash, kWhen, name) == takt::Status::kNotFound);
}

TEST_CASE(move_to_trash_moves_a_link_as_the_link) {
    const Sandbox sandbox{};
    REQUIRE(make_folder(sandbox.base + "/home"));
    REQUIRE(make_folder(sandbox.base + "/home/real"));
    REQUIRE(make_file(sandbox.base + "/home/real/data.txt", "data"));
    REQUIRE(::symlink((sandbox.base + "/home/real").c_str(), (sandbox.base + "/home/link").c_str()) == 0);
    const TrashLocation trash{home_trash_of(sandbox.base)};
    std::string name{};
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/home/link"), trash, kWhen, name) ==
          takt::Status::kOk);
    CHECK(is_link(trash.folder + "/files/link"));
    CHECK(!exists(sandbox.base + "/home/link"));
    CHECK(read_file(sandbox.base + "/home/real/data.txt") == "data");  // the target was never touched
}

TEST_CASE(a_topdir_trash_records_a_relative_path_and_must_belong_to_the_user) {
    const Sandbox sandbox{};
    REQUIRE(make_folder(sandbox.base + "/top"));
    REQUIRE(make_folder(sandbox.base + "/top/sub"));
    REQUIRE(make_file(sandbox.base + "/top/sub/f.txt", "f"));
    TrashLocation trash{};
    trash.topdir = sandbox.base + "/top";
    trash.uid = ::getuid();
    trash.folder = trash.topdir + "/.Trash-" + std::to_string(trash.uid);
    std::string name{};
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/top/sub/f.txt"), trash, kWhen, name) ==
          takt::Status::kOk);
    CHECK(read_file(trash.folder + "/info/f.txt.trashinfo").find("Path=sub/f.txt\n") != std::string::npos);
    CHECK(read_file(trash.folder + "/files/f.txt") == "f");

    TrashLocation other{trash};
    other.uid = ::getuid() + 1U;
    REQUIRE(make_file(sandbox.base + "/top/sub/g.txt", "g"));
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/top/sub/g.txt"), other, kWhen, name) ==
          takt::Status::kPermissionDenied);
    CHECK(exists(sandbox.base + "/top/sub/g.txt"));
}

TEST_CASE(a_shared_trash_needs_the_administrators_folder_and_uses_the_users_own) {
    const Sandbox sandbox{};
    REQUIRE(make_folder(sandbox.base + "/top"));
    REQUIRE(make_file(sandbox.base + "/top/f.txt", "f"));
    TrashLocation trash{};
    trash.topdir = sandbox.base + "/top";
    trash.uid = ::getuid();
    trash.shared = true;
    trash.folder = trash.topdir + "/.Trash/" + std::to_string(trash.uid);
    std::string name{};
    // .Trash is never made here.
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/top/f.txt"), trash, kWhen, name) ==
          takt::Status::kNotFound);
    REQUIRE(make_folder(sandbox.base + "/top/.Trash"));
    REQUIRE(::chmod((sandbox.base + "/top/.Trash").c_str(), 01777) == 0);
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/top/f.txt"), trash, kWhen, name) ==
          takt::Status::kOk);
    CHECK(exists(trash.folder + "/files/f.txt"));
    CHECK(mode_of(trash.folder) == 0700U);
}

TEST_CASE(trash_folders_that_are_links_are_refused) {
    const Sandbox sandbox{};
    REQUIRE(make_folder(sandbox.base + "/home"));
    REQUIRE(make_folder(sandbox.base + "/elsewhere"));
    REQUIRE(make_file(sandbox.base + "/home/f.txt", "f"));
    TrashLocation trash{};
    trash.folder = sandbox.base + "/home/Trash";
    trash.uid = ::getuid();
    std::string name{};

    // The trash itself is a link.
    REQUIRE(::symlink((sandbox.base + "/elsewhere").c_str(), trash.folder.c_str()) == 0);
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/home/f.txt"), trash, kWhen, name) ==
          takt::Status::kInvalidArgument);
    CHECK(exists(sandbox.base + "/home/f.txt"));
    CHECK(!exists(sandbox.base + "/elsewhere/files"));
    REQUIRE(::unlink(trash.folder.c_str()) == 0);

    // files/ is a link.
    REQUIRE(make_folder(trash.folder));
    REQUIRE(::symlink((sandbox.base + "/elsewhere").c_str(), (trash.folder + "/files").c_str()) == 0);
    CHECK(house::platform::prepare_trash(trash) == takt::Status::kInvalidArgument);
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/home/f.txt"), trash, kWhen, name) ==
          takt::Status::kInvalidArgument);
    CHECK(exists(sandbox.base + "/home/f.txt"));
    CHECK(!exists(sandbox.base + "/elsewhere/f.txt"));
}

TEST_CASE(move_to_trash_refuses_the_trash_itself_and_what_holds_it) {
    const Sandbox sandbox{};
    REQUIRE(make_folder(sandbox.base + "/home"));
    const TrashLocation trash{home_trash_of(sandbox.base)};
    REQUIRE(house::platform::prepare_trash(trash) == takt::Status::kOk);
    std::string name{};
    CHECK(house::platform::move_to_trash(target_of(trash.folder + "/files"), trash, kWhen, name) ==
          takt::Status::kInvalidArgument);
    CHECK(house::platform::move_to_trash(target_of(sandbox.base + "/home"), trash, kWhen, name) ==
          takt::Status::kInvalidArgument);
    CHECK(exists(trash.folder + "/files"));
    DeleteTarget contents{target_of(sandbox.base + "/home")};
    contents.keep_root = true;
    CHECK(house::platform::move_to_trash(contents, trash, kWhen, name) == takt::Status::kInvalidArgument);
}
