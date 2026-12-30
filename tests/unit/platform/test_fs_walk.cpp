#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include "platform/fs_walk.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using house::platform::TreeStats;
using house::platform::WalkOptions;

[[nodiscard]] bool make_folder(const std::string& path) {
    return ::mkdir(path.c_str(), 0700) == 0;
}

/// Writes @p size bytes (not a sparse file, so it takes space on disk).
[[nodiscard]] bool make_file(const std::string& path, const std::size_t size) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    for (std::size_t index{0U}; ok && (index < size); ++index) {
        ok = std::fputc('x', stream) != EOF;
    }
    return (stream != nullptr) && (std::fclose(stream) == 0) && ok;
}

[[nodiscard]] std::uint64_t disk_bytes(const std::string& path) {
    struct stat info{};
    return (::lstat(path.c_str(), &info) == 0) ? (static_cast<std::uint64_t>(info.st_blocks) * 512U) : 0U;
}

/// Sets mtime (and atime) to 2001; ctime cannot be set and stays "now".
[[nodiscard]] bool make_old_mtime(const std::string& path) {
    const std::array<timespec, 2U> times{{{1000000000, 0}, {1000000000, 0}}};
    return ::utimensat(AT_FDCWD, path.c_str(), times.data(), AT_SYMLINK_NOFOLLOW) == 0;
}

[[nodiscard]] TreeStats measure(const std::string& path, const WalkOptions& options = WalkOptions{}) {
    TreeStats stats{};
    const takt::Status status{house::platform::measure_tree(path, options, stats)};
    CHECK(status == takt::Status::kOk);
    return stats;
}

/// tree/            a folder
///   a.bin  1000 B
///   sub/b.bin 3000 B
///   sub/deeper/c.bin 10 B
///   link -> ../outside (a folder with a 50000 B file)
struct Tree final {
    test::TempDirectory folder;
    std::string root{folder.path() + "/tree"};
    std::string outside{folder.path() + "/outside"};
    bool ok{make_folder(root) && make_file(root + "/a.bin", 1000U) && make_folder(root + "/sub") &&
            make_file(root + "/sub/b.bin", 3000U) && make_folder(root + "/sub/deeper") &&
            make_file(root + "/sub/deeper/c.bin", 10U) && make_folder(outside) &&
            make_file(outside + "/big.bin", 50000U) && (::symlink("../outside", (root + "/link").c_str()) == 0)};

    [[nodiscard]] std::uint64_t expected_bytes(const bool with_root) const {
        return (with_root ? disk_bytes(root) : 0U) + disk_bytes(root + "/a.bin") + disk_bytes(root + "/sub") +
               disk_bytes(root + "/sub/b.bin") + disk_bytes(root + "/sub/deeper") +
               disk_bytes(root + "/sub/deeper/c.bin") + disk_bytes(root + "/link");
    }
};

}  // namespace

TEST_CASE(walk_counts_a_tree_without_following_links) {
    const Tree tree{};
    REQUIRE(tree.ok);
    const TreeStats stats{measure(tree.root)};
    CHECK(stats.complete());
    CHECK(stats.files == 4U);                                   // a.bin, b.bin, c.bin and the link itself
    CHECK(stats.folders == 3U);                                 // tree, sub, deeper
    CHECK(stats.logical_bytes == (1000U + 3000U + 10U + 10U));  // a link's size is its target's length, "../outside"
    CHECK(stats.bytes == tree.expected_bytes(true));
    CHECK(stats.bytes < 50000U);  // the 50000-byte file outside was not reached through the link
}

TEST_CASE(walk_can_leave_out_the_root_folder) {
    const Tree tree{};
    REQUIRE(tree.ok);
    WalkOptions options{};
    options.include_root = false;
    const TreeStats stats{measure(tree.root, options)};
    CHECK(stats.folders == 2U);
    CHECK(stats.bytes == tree.expected_bytes(false));
}

TEST_CASE(walk_of_a_link_or_a_file_counts_just_it) {
    const Tree tree{};
    REQUIRE(tree.ok);
    const TreeStats link{measure(tree.root + "/link")};
    CHECK(link.files == 1U);
    CHECK(link.folders == 0U);
    CHECK(link.logical_bytes == 10U);  // "../outside"
    const TreeStats file{measure(tree.root + "/a.bin")};
    CHECK(file.files == 1U);
    CHECK(file.logical_bytes == 1000U);
}

TEST_CASE(walk_age_limit_needs_both_mtime_and_ctime_old) {
    const Tree tree{};
    REQUIRE(tree.ok);
    REQUIRE(make_old_mtime(tree.root + "/a.bin"));
    const std::int64_t now{std::time(nullptr)};  // time_t is 64-bit on every supported system
    WalkOptions recent{};
    recent.newer_than = now - 3600;  // everything here changed within the hour: all of it is newer
    const TreeStats kept{measure(tree.root, recent)};
    CHECK(kept.files == 0U);
    CHECK(kept.folders == 0U);
    CHECK(kept.newer == 7U);  // a.bin counts as new too: its old mtime does not hide its new ctime
    CHECK(kept.bytes == 0U);
    WalkOptions future{};
    future.newer_than = now + 3600;  // everything is older than that
    CHECK(measure(tree.root, future).files == 4U);
}

TEST_CASE(walk_counts_hard_links_once_and_only_when_all_are_inside) {
    const test::TempDirectory folder{};
    const std::string tree{folder.path() + "/tree"};
    REQUIRE(make_folder(tree));
    REQUIRE(make_file(tree + "/one", 8192U));
    REQUIRE(::link((tree + "/one").c_str(), (tree + "/two").c_str()) == 0);
    REQUIRE(make_file(tree + "/kept", 8192U));
    REQUIRE(::link((tree + "/kept").c_str(), (folder.path() + "/outside_link").c_str()) == 0);
    WalkOptions options{};
    options.include_root = false;
    const TreeStats stats{measure(tree, options)};
    CHECK(stats.files == 3U);
    CHECK(stats.logical_bytes == 8192U);  // one/two once; kept is shared with a link outside
    CHECK(stats.bytes == disk_bytes(tree + "/one"));
    CHECK(stats.shared_bytes == disk_bytes(tree + "/kept"));
}

TEST_CASE(walk_stops_at_the_depth_limit) {
    const Tree tree{};
    REQUIRE(tree.ok);
    WalkOptions shallow{};
    shallow.max_depth = 1U;
    const TreeStats stats{measure(tree.root, shallow)};
    CHECK(stats.too_deep);
    CHECK(!stats.complete());
    CHECK(stats.folders == 2U);  // tree and sub; sub/deeper was not entered
}

TEST_CASE(walk_reports_cancel_and_folders) {
    const Tree tree{};
    REQUIRE(tree.ok);
    const std::atomic<bool> cancel{true};
    WalkOptions options{};
    options.cancel = &cancel;
    TreeStats stats{};
    CHECK(house::platform::measure_tree(tree.root, options, stats) == takt::Status::kInterrupted);
    CHECK(stats.cancelled);

    std::vector<std::string> entered{};
    WalkOptions watched{};
    watched.on_folder = [&entered](const std::string_view path) { entered.emplace_back(path); };
    static_cast<void>(measure(tree.root, watched));
    CHECK(entered.size() == 3U);
    CHECK(entered.front() == tree.root);
}

TEST_CASE(walk_counts_unreadable_folders_as_errors) {
    if (::geteuid() == 0U) {
        return;  // root reads everything: nothing to check
    }
    const Tree tree{};
    REQUIRE(tree.ok);
    REQUIRE(::chmod((tree.root + "/sub").c_str(), 0000) == 0);
    const TreeStats stats{measure(tree.root)};
    CHECK(::chmod((tree.root + "/sub").c_str(), 0700) == 0);
    CHECK(stats.errors == 1U);
    CHECK(!stats.complete());
}

TEST_CASE(walk_refuses_bad_paths) {
    TreeStats stats{};
    using house::platform::measure_tree;
    CHECK(measure_tree("relative", WalkOptions{}, stats) == takt::Status::kInvalidArgument);
    CHECK(measure_tree("/a//b", WalkOptions{}, stats) == takt::Status::kInvalidArgument);
    CHECK(measure_tree("/does/not/exist", WalkOptions{}, stats) == takt::Status::kNotFound);
}
