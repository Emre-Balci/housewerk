// The space explorer over folders the test makes in its own temporary folder. It only reads.

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <vector>

#include "core/model/item_builder.hpp"
#include "features/explorer/explorer.hpp"
#include "features/explorer/explorer_format.hpp"
#include "platform/fs_delete.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace explorer = house::explorer;

namespace {

/// Writes @p size bytes (not sparse, so they take space on disk).
[[nodiscard]] bool make_file(const std::string& path, const std::size_t size) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    for (std::size_t index{0U}; ok && (index < size); ++index) {
        ok = std::fputc('x', stream) != EOF;
    }
    return (stream != nullptr) && (std::fclose(stream) == 0) && ok;
}

/// base/ big/ (data 64 KiB, data-link: a hard link of data, small/ 8 KiB), f1..f5 (4 KiB each).
/// A hard link is counted where the walk meets it first, and the order of a listing depends on the file system
/// (tmpfs lists the newest entry first, ext4 by hash): both links are in big/, so big holds the 64 KiB either way.
struct Fixture final {
    test::TempDirectory folder;
    std::string base;

    Fixture() {
        const house::Expected<std::string> real{house::platform::real_path_of(folder.path())};
        CHECK(real.has_value());
        base = real.value();
        CHECK(::mkdir((base + "/big").c_str(), 0700) == 0);
        CHECK(make_file(base + "/big/data", 65536U));
        CHECK(::mkdir((base + "/big/small").c_str(), 0700) == 0);
        CHECK(make_file(base + "/big/small/s", 8192U));
        for (int index{1}; index <= 5; ++index) {
            CHECK(make_file(base + "/f" + std::to_string(index), 4096U));
        }
        CHECK(::link((base + "/big/data").c_str(), (base + "/big/data-link").c_str()) == 0);
    }
};

[[nodiscard]] std::uint64_t disk(const std::string& path) {
    struct stat info{};
    return (::lstat(path.c_str(), &info) == 0) ? (static_cast<std::uint64_t>(info.st_blocks) * 512U) : 0U;
}

}  // namespace

TEST_CASE(explorer_keeps_the_largest_and_sums_the_rest) {
    const Fixture fixture{};
    explorer::ExploreOptions options{};
    options.top_folders = 1U;
    options.top_files = 2U;
    explorer::ExploreResult result{};
    REQUIRE(explorer::explore(fixture.base, options, result) == takt::Status::kOk);
    const explorer::ExplorerNode& root{result.root};
    CHECK(root.name == fixture.base);
    CHECK(root.files == 8U);    // data, data-link, s, f1..f5
    CHECK(root.folders == 2U);  // big, small
    REQUIRE(root.children.size() == 1U);
    CHECK(root.children[0].name == "big");
    // The hard link is counted once, where it was met first: big lists one of data and data-link.
    REQUIRE(root.children[0].large_files.size() == 1U);
    CHECK(((root.children[0].large_files[0].name == "data") || (root.children[0].large_files[0].name == "data-link")));
    // With top_files 2, the rest of the root's files is "other".
    CHECK(root.large_files.size() == 2U);
    std::uint64_t sum{root.own_bytes + root.other_file_bytes + root.other_folder_bytes};
    for (const explorer::ExplorerNode& child : root.children) {
        sum += child.bytes;
    }
    for (const explorer::ExplorerFile& file : root.large_files) {
        sum += file.bytes;
    }
    CHECK(sum == root.bytes);
    CHECK(root.other_file_count == 3U);
    const std::uint64_t expected{disk(fixture.base) + disk(fixture.base + "/big") + disk(fixture.base + "/big/small") +
                                 disk(fixture.base + "/big/data") + disk(fixture.base + "/big/small/s") +
                                 (5U * disk(fixture.base + "/f1"))};
    CHECK(root.bytes == expected);
    CHECK(!result.cancelled);
    CHECK(result.errors == 0U);
}

TEST_CASE(explorer_rows_put_the_biggest_first_and_say_what_is_left) {
    const Fixture fixture{};
    explorer::ExploreResult result{};
    REQUIRE(explorer::explore(fixture.base, explorer::ExploreOptions{}, result) == takt::Status::kOk);
    const std::vector<explorer::ExplorerRow> rows{explorer::flatten(result, 1U, 2U)};
    REQUIRE(rows.size() == 4U);  // root, big, one more, "other"
    CHECK(rows[0].depth == 0U);
    CHECK(rows[1].name == "big");
    CHECK(rows[1].depth == 1U);
    CHECK(rows[3].kind == explorer::RowKind::kOther);
    CHECK(rows[3].bytes > 0U);
    const std::vector<explorer::ExplorerRow> deeper{explorer::flatten(result, 2U, 10U)};
    bool small{false};
    for (const explorer::ExplorerRow& row : deeper) {
        small = small || ((row.name == "small") && (row.depth == 2U) && (row.path == fixture.base + "/big/small"));
    }
    CHECK(small);
    const std::string text{explorer::render_text(result, rows)};
    CHECK(text.find("big/") != std::string::npos);
    CHECK(text.find("100.0%") != std::string::npos);
    const std::string json{explorer::render_json(result, rows)};
    CHECK(json.find(R"("kind": "other")") != std::string::npos);
    CHECK(json.find(R"("schema": 1)") != std::string::npos);
}

TEST_CASE(explorer_reads_swap_files) {
    const std::vector<std::string> swaps{
        explorer::parse_swaps("Filename\t\t\t\tType\t\tSize\t\tUsed\t\tPriority\n"
                              "/dev/nvme0n1p3                          partition\t8388604\t\t0\t\t-2\n"
                              "/swap\\040file                          file\t\t2097148\t\t0\t\t-3\n")};
    REQUIRE(swaps.size() == 1U);
    CHECK(swaps[0] == "/swap file");
    CHECK(explorer::parse_swaps("").empty());
}

TEST_CASE(explorer_reports_swap_files_it_meets) {
    const Fixture fixture{};
    explorer::ExploreOptions options{};
    options.swap_files = {fixture.base + "/f3"};
    explorer::ExploreResult result{};
    REQUIRE(explorer::explore(fixture.base, options, result) == takt::Status::kOk);
    REQUIRE(result.references.size() == 1U);
    CHECK(result.references[0].kind == explorer::ReferenceKind::kSwapFile);
    CHECK(result.references[0].path == fixture.base + "/f3");
}

TEST_CASE(explorer_finds_the_catalog_items_of_a_folder) {
    house::core::TargetUser ana{};
    ana.account.name = "ana";
    ana.account.uid = 1000U;
    ana.environment.user = "ana";
    ana.environment.home = "/home/ana";
    ana.environment.cache_home = "/home/ana/.cache";
    ana.environment.variables = {{"HOME", "/home/ana"}, {"XDG_CACHE_HOME", "/home/ana/.cache"}};
    house::core::ItemOwner owner{};
    owner.user = "ana";
    owner.uid = 1000U;
    owner.home = "/home/ana";
    std::vector<house::core::Item> items{};
    items.push_back(house::core::ItemBuilder{"user.cache.pip", "pip cache", house::core::Group::kSafe}
                        .action("delete")
                        .probe("size")
                        .path("${XDG_CACHE_HOME}/pip")
                        .owned_by(owner)
                        .take());
    items.push_back(house::core::ItemBuilder{"browser.chrome.cache", "Chrome", house::core::Group::kSafe}
                        .action("delete")
                        .probe("size")
                        .path("~/.cache/google-chrome/*/Cache")
                        .owned_by(owner)
                        .take());
    items.push_back(house::core::ItemBuilder{"system.apt", "APT", house::core::Group::kSystem}
                        .action("delete")
                        .probe("size")
                        .path("/var/cache/apt/archives")
                        .take());
    // ~/.cache holds both of ana's items; a folder inside pip's is covered by it.
    std::vector<explorer::CatalogMatch> matches{explorer::catalog_matches("/home/ana/.cache", items, {ana})};
    REQUIRE(matches.size() == 2U);
    CHECK(matches[0].item_id == "user.cache.pip@ana");
    CHECK(matches[0].relation == explorer::Relation::kInside);
    CHECK(matches[0].item_path == "/home/ana/.cache/pip");
    matches = explorer::catalog_matches("/home/ana/.cache/pip/http", items, {ana});
    REQUIRE(matches.size() == 1U);
    CHECK(matches[0].relation == explorer::Relation::kCovers);
    matches = explorer::catalog_matches("/home/ana/.cache/google-chrome/Default/Cache/x", items, {ana});
    REQUIRE(matches.size() == 1U);
    CHECK(matches[0].item_id == "browser.chrome.cache@ana");
    matches = explorer::catalog_matches("/var", items, {ana});
    REQUIRE(matches.size() == 1U);
    CHECK(matches[0].item_id == "system.apt");
    // Another user's items are not expanded with ana's home.
    owner.uid = 1001U;
    owner.user = "bob";
    const std::vector<house::core::Item> bobs{
        house::core::ItemBuilder{"user.cache.pip", "pip cache", house::core::Group::kSafe}
            .action("delete")
            .probe("size")
            .path("${XDG_CACHE_HOME}/pip")
            .owned_by(owner)
            .take()};
    CHECK(explorer::catalog_matches("/home/ana/.cache", bobs, {ana}).empty());
}
