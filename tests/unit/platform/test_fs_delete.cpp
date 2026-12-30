// The delete walker, on real files in the test's own temporary folder (AGENTS.md: deleting tests never touch anything
// else). Each test checks what must be gone and, as important, what must still be there.

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>

#include "platform/fs_delete.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using house::platform::DeleteStats;
using house::platform::DeleteTarget;
using house::platform::WalkOptions;

[[nodiscard]] bool make_folder(const std::string& path) {
    return ::mkdir(path.c_str(), 0700) == 0;
}

[[nodiscard]] bool make_file(const std::string& path, const std::size_t size) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    for (std::size_t index{0U}; ok && (index < size); ++index) {
        ok = std::fputc('x', stream) != EOF;
    }
    return (stream != nullptr) && (std::fclose(stream) == 0) && ok;
}

[[nodiscard]] bool exists(const std::string& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

[[nodiscard]] std::uint64_t size_of(const std::string& path) {
    struct stat info{};
    return (::lstat(path.c_str(), &info) == 0) ? static_cast<std::uint64_t>(info.st_size) : 0U;
}

/// A target for @p path as it is now (what planning records).
[[nodiscard]] DeleteTarget target_of(const std::string& path, const bool keep_root = false) {
    DeleteTarget target{};
    target.path = path;
    target.keep_root = keep_root;
    const takt::Result<house::platform::PathIdentity> identity{house::platform::identify_path(path)};
    CHECK(identity.has_value());
    target.identity = identity.value_or(house::platform::PathIdentity{});
    return target;
}

/// sandbox/
///   tree/a.bin  tree/sub/b.bin  tree/sub/deeper/c.bin
///   tree/link -> ../outside        (must never be followed)
///   outside/keep.bin               (must survive every test)
struct Sandbox final {
    test::TempDirectory folder;
    std::string tree{folder.path() + "/tree"};
    std::string outside{folder.path() + "/outside"};
    bool ok{make_folder(tree) && make_file(tree + "/a.bin", 1000U) && make_folder(tree + "/sub") &&
            make_file(tree + "/sub/b.bin", 3000U) && make_folder(tree + "/sub/deeper") &&
            make_file(tree + "/sub/deeper/c.bin", 10U) && make_folder(outside) &&
            make_file(outside + "/keep.bin", 5000U) && (::symlink("../outside", (tree + "/link").c_str()) == 0)};

    [[nodiscard]] bool outside_intact() const {
        return exists(outside) && (size_of(outside + "/keep.bin") == 5000U);
    }
};

}  // namespace

TEST_CASE(delete_removes_a_tree_and_never_follows_links) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target_of(sandbox.tree), WalkOptions{}, stats) == takt::Status::kOk);
    CHECK(!exists(sandbox.tree));
    CHECK(sandbox.outside_intact());
    CHECK(stats.files == 4U);  // three files and the link
    CHECK(stats.folders == 3U);
    CHECK(stats.errors == 0U);
    CHECK(stats.freed_bytes > 4000U);
}

TEST_CASE(delete_contents_keeps_the_folder) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target_of(sandbox.tree, true), WalkOptions{}, stats) == takt::Status::kOk);
    CHECK(exists(sandbox.tree));
    CHECK(!exists(sandbox.tree + "/a.bin"));
    CHECK(!exists(sandbox.tree + "/sub"));
    CHECK(sandbox.outside_intact());
    CHECK(stats.folders == 2U);
}

TEST_CASE(delete_of_a_link_root_removes_only_the_link) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target_of(sandbox.tree + "/link"), WalkOptions{}, stats) == takt::Status::kOk);
    CHECK(!exists(sandbox.tree + "/link"));
    CHECK(sandbox.outside_intact());
    CHECK(stats.files == 1U);
}

TEST_CASE(delete_refuses_a_root_replaced_since_planning) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    const DeleteTarget planned{target_of(sandbox.tree)};
    // After planning, the folder is moved away and a link to the outside folder takes its name.
    REQUIRE(::rename(sandbox.tree.c_str(), (sandbox.folder.path() + "/moved").c_str()) == 0);
    REQUIRE(::symlink("outside", sandbox.tree.c_str()) == 0);
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(planned, WalkOptions{}, stats) == takt::Status::kAlreadyExists);
    CHECK(exists(sandbox.tree));
    CHECK(sandbox.outside_intact());
    CHECK(exists(sandbox.folder.path() + "/moved/a.bin"));
    // Replaced by another real folder: refused too.
    REQUIRE(::unlink(sandbox.tree.c_str()) == 0);
    REQUIRE(make_folder(sandbox.tree));
    CHECK(house::platform::delete_tree(planned, WalkOptions{}, stats) == takt::Status::kAlreadyExists);
    CHECK(exists(sandbox.tree));
}

TEST_CASE(delete_of_a_missing_root_does_nothing) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    DeleteTarget target{target_of(sandbox.tree + "/a.bin")};
    REQUIRE(::unlink((sandbox.tree + "/a.bin").c_str()) == 0);
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target, WalkOptions{}, stats) == takt::Status::kNotFound);
    target.path = sandbox.folder.path() + "/no/such/parent";
    CHECK(house::platform::delete_tree(target, WalkOptions{}, stats) == takt::Status::kNotFound);
}

TEST_CASE(delete_refuses_the_root_folder_and_bad_paths) {
    DeleteTarget target{};
    target.path = "/";
    target.identity.folder = true;
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target, WalkOptions{}, stats) == takt::Status::kInvalidArgument);
    target.path = "relative/path";
    CHECK(house::platform::delete_tree(target, WalkOptions{}, stats) == takt::Status::kInvalidArgument);
    target.path = "/a/../b";
    CHECK(house::platform::delete_tree(target, WalkOptions{}, stats) == takt::Status::kInvalidArgument);
}

TEST_CASE(delete_keeps_new_entries_and_the_folders_holding_them) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    const std::int64_t now{std::time(nullptr)};
    WalkOptions recent{};
    recent.newer_than = now - 3600;  // everything was made within the hour: all of it is kept
    DeleteStats kept{};
    CHECK(house::platform::delete_tree(target_of(sandbox.tree), recent, kept) == takt::Status::kOk);
    CHECK(exists(sandbox.tree + "/sub/deeper/c.bin"));
    CHECK(kept.files == 0U);
    CHECK(kept.folders == 0U);
    CHECK(kept.kept > 0U);
    WalkOptions old{};
    old.newer_than = now + 3600;  // everything is older than that: all of it goes
    DeleteStats removed{};
    CHECK(house::platform::delete_tree(target_of(sandbox.tree), old, removed) == takt::Status::kOk);
    CHECK(!exists(sandbox.tree));
    CHECK(sandbox.outside_intact());
}

TEST_CASE(delete_keeps_a_folder_whose_contents_could_not_all_go) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    WalkOptions shallow{};
    shallow.max_depth = 1U;  // sub/deeper is too deep: it stays, and so do sub and tree
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target_of(sandbox.tree), shallow, stats) == takt::Status::kOk);
    CHECK(stats.too_deep);
    CHECK(exists(sandbox.tree + "/sub/deeper/c.bin"));
    CHECK(!exists(sandbox.tree + "/a.bin"));
    CHECK(!exists(sandbox.tree + "/sub/b.bin"));
    CHECK(exists(sandbox.tree));
    CHECK(stats.errors == 0U);  // keeping a folder that is not empty is not an error
}

TEST_CASE(delete_frees_hard_linked_files_only_with_their_last_link) {
    const test::TempDirectory folder{};
    const std::string tree{folder.path() + "/tree"};
    REQUIRE(make_folder(tree));
    REQUIRE(make_file(tree + "/one", 8192U));
    REQUIRE(::link((tree + "/one").c_str(), (tree + "/two").c_str()) == 0);
    REQUIRE(make_file(tree + "/kept", 8192U));
    REQUIRE(::link((tree + "/kept").c_str(), (folder.path() + "/outside_link").c_str()) == 0);
    struct stat one{};
    REQUIRE(::lstat((tree + "/one").c_str(), &one) == 0);
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target_of(tree, true), WalkOptions{}, stats) == takt::Status::kOk);
    CHECK(stats.files == 3U);
    CHECK(stats.freed_bytes == (static_cast<std::uint64_t>(one.st_blocks) * 512U));  // only one/two's space
    CHECK(size_of(folder.path() + "/outside_link") == 8192U);
}

TEST_CASE(delete_counts_what_it_cannot_remove) {
    if (::geteuid() == 0U) {
        return;  // root may remove anything: nothing to check
    }
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    REQUIRE(::chmod((sandbox.tree + "/sub/deeper").c_str(), 0500) == 0);  // c.bin cannot be removed
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target_of(sandbox.tree), WalkOptions{}, stats) == takt::Status::kOk);
    CHECK(::chmod((sandbox.tree + "/sub/deeper").c_str(), 0700) == 0);
    CHECK(stats.errors == 1U);
    CHECK(exists(sandbox.tree + "/sub/deeper/c.bin"));
    CHECK(!exists(sandbox.tree + "/a.bin"));
    CHECK(sandbox.outside_intact());
}

TEST_CASE(delete_stops_when_cancelled) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    const std::atomic<bool> cancel{true};
    WalkOptions options{};
    options.cancel = &cancel;
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target_of(sandbox.tree), options, stats) == takt::Status::kInterrupted);
    CHECK(exists(sandbox.tree + "/a.bin"));
}

TEST_CASE(keep_root_on_a_file_is_refused) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(target_of(sandbox.tree + "/a.bin", true), WalkOptions{}, stats) ==
          takt::Status::kInvalidArgument);
    CHECK(exists(sandbox.tree + "/a.bin"));
}

TEST_CASE(truncate_empties_the_planned_regular_file_only) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    const std::string log{sandbox.tree + "/a.bin"};
    const DeleteTarget planned{target_of(log)};
    std::uint64_t freed{0U};
    CHECK(house::platform::truncate_file(planned, freed) == takt::Status::kOk);
    CHECK(exists(log));
    CHECK(size_of(log) == 0U);
    CHECK(freed > 0U);
    // A link is never truncated through, and a replaced file is refused.
    CHECK(house::platform::truncate_file(target_of(sandbox.tree + "/link"), freed) == takt::Status::kInvalidArgument);
    CHECK(house::platform::truncate_file(target_of(sandbox.tree), freed) == takt::Status::kInvalidArgument);
    REQUIRE(::unlink(log.c_str()) == 0);
    REQUIRE(make_file(log, 100U));
    CHECK(house::platform::truncate_file(planned, freed) == takt::Status::kAlreadyExists);
    CHECK(size_of(log) == 100U);
    CHECK(sandbox.outside_intact());
}

TEST_CASE(a_file_changed_after_planning_is_refused) {
    const Sandbox sandbox{};
    REQUIRE(sandbox.ok);
    const std::string file{sandbox.tree + "/a.bin"};
    const DeleteTarget planned{target_of(file)};
    // Changed after planning (its ctime moves on): refused, even though device and inode are the same.
    const struct timespec pause{0, 20000000};
    static_cast<void>(::nanosleep(&pause, nullptr));
    REQUIRE(::chmod(file.c_str(), 0600) == 0);
    DeleteStats stats{};
    CHECK(house::platform::delete_tree(planned, WalkOptions{}, stats) == takt::Status::kAlreadyExists);
    CHECK(exists(file));
    // Deleted and made again (the file system may reuse the inode number at once): refused too.
    const DeleteTarget replanned{target_of(file)};
    REQUIRE(::unlink(file.c_str()) == 0);
    REQUIRE(make_file(file, 7U));
    CHECK(house::platform::delete_tree(replanned, WalkOptions{}, stats) == takt::Status::kAlreadyExists);
    CHECK(size_of(file) == 7U);
}

TEST_CASE(delete_can_leave_sockets_fifos_and_devices) {
    const test::TempDirectory folder{};
    const std::string tree{folder.path() + "/tmp-like"};
    REQUIRE(make_folder(tree));
    REQUIRE(make_file(tree + "/old.txt", 10U));
    REQUIRE(::mkfifo((tree + "/agent.fifo").c_str(), 0600) == 0);

    WalkOptions keep{};
    keep.keep_special = true;
    DeleteStats kept{};
    REQUIRE(house::platform::delete_tree(target_of(tree, true), keep, kept) == takt::Status::kOk);
    CHECK(!exists(tree + "/old.txt"));
    CHECK(exists(tree + "/agent.fifo"));
    CHECK(kept.kept >= 1U);

    DeleteStats removed{};
    REQUIRE(house::platform::delete_tree(target_of(tree, true), WalkOptions{}, removed) == takt::Status::kOk);
    CHECK(!exists(tree + "/agent.fifo"));
}
