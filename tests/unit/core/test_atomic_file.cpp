#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "core/store/atomic_file.hpp"
#include "store_fixture.hpp"
#include "takt/core/status.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::ensure_folder;
using house::core::read_small_file;
using house::core::write_file_atomically;
using store_test::exists;
using store_test::write_text;

TEST_CASE(atomic_write_creates_folders_and_the_file) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/a/b/c/file.txt"};
    CHECK(write_file_atomically(path, "hello\n", 0600) == takt::Status::kOk);
    const auto content{read_small_file(path, 100U)};
    REQUIRE(content.has_value());
    CHECK(content.value() == "hello\n");
    struct stat info{};
    REQUIRE(::stat(path.c_str(), &info) == 0);
    CHECK((info.st_mode & 07777U) == 0600U);
    REQUIRE(::stat((folder.path() + "/a/b/c").c_str(), &info) == 0);
    CHECK((info.st_mode & 07777U) == 0700U);
}

TEST_CASE(atomic_write_replaces_content_and_leaves_no_temporary_file) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/file.txt"};
    REQUIRE(write_file_atomically(path, "first version, rather long", 0600) == takt::Status::kOk);
    REQUIRE(write_file_atomically(path, "second", 0640) == takt::Status::kOk);
    const auto content{read_small_file(path, 100U)};
    REQUIRE(content.has_value());
    CHECK(content.value() == "second");
    struct stat info{};
    REQUIRE(::stat(path.c_str(), &info) == 0);
    CHECK((info.st_mode & 07777U) == 0640U);
    const std::vector<std::string> names{folder.list()};
    REQUIRE(names.size() == 1U);
    CHECK(names.front() == "file.txt");
}

TEST_CASE(atomic_write_removes_its_temporary_file_on_failure) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    // A folder at the target's name: the rename fails after the content was written.
    REQUIRE(::mkdir((folder.path() + "/target").c_str(), 0700) == 0);
    CHECK(write_file_atomically(folder.path() + "/target", "x", 0600) != takt::Status::kOk);
    CHECK(folder.list().size() == 1U);
}

TEST_CASE(atomic_write_refuses_a_symlinked_parent) {
    // As root the link below is root's, in a folder only root can write: trusted by design (see the next test).
    if (::geteuid() == 0U) {
        return;
    }
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    REQUIRE(::mkdir((folder.path() + "/real").c_str(), 0700) == 0);
    REQUIRE(::symlink("real", (folder.path() + "/link").c_str()) == 0);
    CHECK(write_file_atomically(folder.path() + "/link/file.txt", "x", 0600) == takt::Status::kInvalidArgument);
    CHECK(!exists(folder.path() + "/real/file.txt"));
    CHECK(ensure_folder(folder.path() + "/link/deeper") == takt::Status::kInvalidArgument);
    CHECK(!exists(folder.path() + "/real/deeper"));
}

TEST_CASE(open_folder_follows_links_only_root_can_change) {
    // Merged-/usr systems have /bin -> usr/bin, a link of root in a folder of root: followed. Elsewhere /bin is a
    // real folder, opened as usual. Either way it opens.
    CHECK(house::core::open_folder("/bin", false).has_value());
    // /proc/self is a link of root in a folder of root too (procfs): followed to the process's own folder.
    CHECK(house::core::open_folder("/proc/self", false).has_value());
}

TEST_CASE(atomic_write_refuses_bad_paths) {
    CHECK(write_file_atomically("relative.txt", "x", 0600) == takt::Status::kInvalidArgument);
    CHECK(write_file_atomically("/tmp/../etc/x", "x", 0600) == takt::Status::kInvalidArgument);
    CHECK(write_file_atomically("/", "x", 0600) == takt::Status::kInvalidArgument);
}

TEST_CASE(ensure_folder_is_idempotent) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    CHECK(ensure_folder(folder.path() + "/x/y") == takt::Status::kOk);
    CHECK(ensure_folder(folder.path() + "/x/y") == takt::Status::kOk);
    CHECK(ensure_folder(folder.path()) == takt::Status::kOk);
}

TEST_CASE(read_small_file_reports_a_missing_file) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    CHECK(read_small_file(folder.path() + "/none", 10U).status() == takt::Status::kNotFound);
}

TEST_CASE(read_small_file_refuses_a_file_that_is_too_large) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/big"};
    REQUIRE(write_text(path, "0123456789"));
    CHECK(read_small_file(path, 10U).has_value());
    CHECK(read_small_file(path, 9U).status() == takt::Status::kResourceLimit);
    const std::string empty{folder.path() + "/empty"};
    REQUIRE(write_text(empty, ""));
    const auto content{read_small_file(empty, 0U)};
    REQUIRE(content.has_value());
    CHECK(content.value().empty());
}

TEST_CASE(read_small_file_refuses_a_fifo_without_blocking) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const std::string path{folder.path() + "/pipe"};
    REQUIRE(::mkfifo(path.c_str(), 0600) == 0);
    CHECK(read_small_file(path, 100U).status() == takt::Status::kInvalidArgument);
}

TEST_CASE(read_small_file_refuses_a_symlink_and_a_folder) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    REQUIRE(write_text(folder.path() + "/real", "x"));
    REQUIRE(::symlink("real", (folder.path() + "/link").c_str()) == 0);
    CHECK(!read_small_file(folder.path() + "/link", 100U).has_value());
    CHECK(read_small_file(folder.path(), 100U).status() == takt::Status::kInvalidArgument);
}

// Root's folders in /etc, /var/lib and /var/log stay readable for everyone (the system's policy.json); the rest of
// what Housewerk makes stays private.
TEST_CASE(new_folders_are_private_except_roots_in_a_public_root_folder) {
    using house::core::folder_mode_for;
    CHECK(folder_mode_for(true, 0U, 0755U) == 0755U);     // root in /etc
    CHECK(folder_mode_for(true, 0U, 040755U) == 0755U);   // the type bits do not matter
    CHECK(folder_mode_for(true, 0U, 01777U) == 0755U);    // root in /tmp (a test prefix)
    CHECK(folder_mode_for(true, 0U, 0700U) == 0700U);     // root in /root
    CHECK(folder_mode_for(true, 0U, 0751U) == 0700U);     // others may enter but not read
    CHECK(folder_mode_for(true, 1000U, 0755U) == 0700U);  // root in a user's folder
    CHECK(folder_mode_for(false, 0U, 0755U) == 0700U);    // a user, even in a public folder
    CHECK(folder_mode_for(false, 1000U, 0755U) == 0700U);
}
