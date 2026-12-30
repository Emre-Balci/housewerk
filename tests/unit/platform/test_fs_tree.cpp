// The tree walk for visitors, over folders the test makes in its own temporary folder.

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

#include "platform/fs_delete.hpp"
#include "platform/fs_tree.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::platform::NotEntered;
using house::platform::TreeEntry;

namespace {

[[nodiscard]] bool make_file(const std::string& path, const std::size_t size) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    for (std::size_t index{0U}; ok && (index < size); ++index) {
        ok = std::fputc('x', stream) != EOF;
    }
    return (stream != nullptr) && (std::fclose(stream) == 0) && ok;
}

/// Writes what the walk reports as lines: "+name@depth", "-" (or "-!" unreadable), "f:name", "n:name".
class Recorder final : public house::platform::TreeVisitor {
public:
    void enter_folder(const TreeEntry& folder, const std::size_t depth) override {
        lines.push_back("+" + std::string{folder.name} + "@" + std::to_string(depth));
    }
    void leave_folder(const bool readable) override {
        lines.emplace_back(readable ? "-" : "-!");
    }
    void file(const TreeEntry& entry) override {
        lines.push_back(((entry.kind == house::platform::EntryKind::kLink) ? "l:" : "f:") + std::string{entry.name});
    }
    void not_entered(const TreeEntry& folder, const NotEntered reason) override {
        lines.push_back(((reason == NotEntered::kTooDeep) ? "deep:" : "mount:") + std::string{folder.name});
    }

    std::vector<std::string> lines;
};

[[nodiscard]] bool has(const std::vector<std::string>& lines, const std::string& line) {
    return std::find(lines.begin(), lines.end(), line) != lines.end();
}

/// base/ a.txt, sub/ (b.txt, deeper/ c.txt), link -> sub
struct Fixture final {
    test::TempDirectory folder;
    std::string base;

    Fixture() {
        const house::Expected<std::string> real{house::platform::real_path_of(folder.path())};
        CHECK(real.has_value());
        base = real.value();
        CHECK(make_file(base + "/a.txt", 10U));
        CHECK(::mkdir((base + "/sub").c_str(), 0700) == 0);
        CHECK(make_file(base + "/sub/b.txt", 10U));
        CHECK(::mkdir((base + "/sub/deeper").c_str(), 0700) == 0);
        CHECK(make_file(base + "/sub/deeper/c.txt", 10U));
        CHECK(::symlink("sub", (base + "/link").c_str()) == 0);
    }
};

}  // namespace

TEST_CASE(tree_walk_reports_folders_in_order_and_links_as_themselves) {
    const Fixture fixture{};
    Recorder recorder{};
    house::platform::TreeWalkStats stats{};
    REQUIRE(house::platform::walk_tree(fixture.base, {}, recorder, stats) == takt::Status::kOk);
    const std::vector<std::string>& lines{recorder.lines};
    REQUIRE(!lines.empty());
    CHECK(lines.front() == "+" + fixture.base + "@0");
    CHECK(lines.back() == "-");
    CHECK(has(lines, "f:a.txt"));
    CHECK(has(lines, "+sub@1"));
    CHECK(has(lines, "+deeper@2"));
    CHECK(has(lines, "f:c.txt"));
    CHECK(has(lines, "l:link"));  // never followed: b.txt is met once
    std::size_t entered{0U};
    std::size_t left{0U};
    std::size_t b_files{0U};
    for (const std::string& line : lines) {
        entered += (line.front() == '+') ? 1U : 0U;
        left += (line.front() == '-') ? 1U : 0U;
        b_files += (line == "f:b.txt") ? 1U : 0U;
    }
    CHECK(entered == 3U);
    CHECK(left == 3U);
    CHECK(b_files == 1U);
    CHECK(stats.errors == 0U);
}

TEST_CASE(tree_walk_stops_at_the_depth_limit) {
    const Fixture fixture{};
    Recorder recorder{};
    house::platform::TreeWalkOptions options{};
    options.max_depth = 1U;
    house::platform::TreeWalkStats stats{};
    REQUIRE(house::platform::walk_tree(fixture.base, options, recorder, stats) == takt::Status::kOk);
    CHECK(has(recorder.lines, "+sub@1"));
    CHECK(has(recorder.lines, "deep:deeper"));
    CHECK(!has(recorder.lines, "f:c.txt"));
}

TEST_CASE(tree_walk_reports_unreadable_folders) {
    if (::geteuid() == 0U) {
        return;  // root reads every folder
    }
    const Fixture fixture{};
    REQUIRE(::chmod((fixture.base + "/sub").c_str(), 0000) == 0);
    Recorder recorder{};
    house::platform::TreeWalkStats stats{};
    const takt::Status status{house::platform::walk_tree(fixture.base, {}, recorder, stats)};
    CHECK(::chmod((fixture.base + "/sub").c_str(), 0700) == 0);
    REQUIRE(status == takt::Status::kOk);
    CHECK(has(recorder.lines, "+sub@1"));
    CHECK(has(recorder.lines, "-!"));
    CHECK(stats.errors == 1U);
}

TEST_CASE(tree_walk_refuses_what_is_not_a_folder) {
    const Fixture fixture{};
    Recorder recorder{};
    house::platform::TreeWalkStats stats{};
    CHECK(house::platform::walk_tree(fixture.base + "/a.txt", {}, recorder, stats) == takt::Status::kNotFound);
    CHECK(house::platform::walk_tree(fixture.base + "/link", {}, recorder, stats) == takt::Status::kNotFound);
    CHECK(house::platform::walk_tree(fixture.base + "/none", {}, recorder, stats) == takt::Status::kNotFound);
    CHECK(house::platform::walk_tree("relative", {}, recorder, stats) == takt::Status::kInvalidArgument);
    CHECK(house::platform::walk_tree(fixture.base + "/sub/..", {}, recorder, stats) == takt::Status::kInvalidArgument);
    CHECK(recorder.lines.empty());
}

TEST_CASE(tree_walk_stops_when_cancelled) {
    const Fixture fixture{};
    Recorder recorder{};
    const std::atomic<bool> cancel{true};
    house::platform::TreeWalkOptions options{};
    options.cancel = &cancel;
    house::platform::TreeWalkStats stats{};
    CHECK(house::platform::walk_tree(fixture.base, options, recorder, stats) == takt::Status::kInterrupted);
    CHECK(stats.cancelled);
}
