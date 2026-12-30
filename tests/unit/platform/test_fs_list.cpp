// Listing a folder: kinds, hidden entries, links not followed, the entry limit, refusals.

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "platform/fs_list.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::platform::EntryKind;
using house::platform::FolderEntry;

namespace {

[[nodiscard]] const FolderEntry* find_entry(const std::vector<FolderEntry>& entries, const std::string& name) {
    const auto found{std::find_if(entries.begin(), entries.end(),
                                  [&name](const FolderEntry& entry) noexcept { return entry.name == name; })};
    return (found == entries.end()) ? nullptr : &*found;
}

}  // namespace

TEST_CASE(list_folder_reports_kinds_and_hidden_entries) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(::mkdir((base + "/sub").c_str(), 0700) == 0);
    REQUIRE(::mkdir((base + "/.hidden").c_str(), 0700) == 0);
    std::FILE* const stream{std::fopen((base + "/file").c_str(), "w")};
    REQUIRE(stream != nullptr);
    REQUIRE(std::fclose(stream) == 0);
    REQUIRE(::symlink((base + "/sub").c_str(), (base + "/link").c_str()) == 0);

    std::vector<FolderEntry> entries{};
    REQUIRE(house::platform::list_folder(base, 100U, entries) == takt::Status::kOk);
    CHECK(entries.size() == 4U);
    REQUIRE(find_entry(entries, "sub") != nullptr);
    CHECK(find_entry(entries, "sub")->kind == EntryKind::kFolder);
    REQUIRE(find_entry(entries, ".hidden") != nullptr);
    CHECK(find_entry(entries, ".hidden")->kind == EntryKind::kFolder);
    REQUIRE(find_entry(entries, "file") != nullptr);
    CHECK(find_entry(entries, "file")->kind == EntryKind::kFile);
    CHECK(find_entry(entries, "file")->mtime > 0);
    REQUIRE(find_entry(entries, "link") != nullptr);
    CHECK(find_entry(entries, "link")->kind == EntryKind::kLink);
    CHECK(find_entry(entries, ".") == nullptr);
    CHECK(find_entry(entries, "..") == nullptr);
}

TEST_CASE(list_folder_refuses_links_missing_paths_and_bad_paths) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(::mkdir((base + "/sub").c_str(), 0700) == 0);
    REQUIRE(::symlink((base + "/sub").c_str(), (base + "/link").c_str()) == 0);
    std::vector<FolderEntry> entries{};
    CHECK(house::platform::list_folder(base + "/link", 100U, entries) == takt::Status::kNotFound);
    CHECK(house::platform::list_folder(base + "/missing", 100U, entries) == takt::Status::kNotFound);
    CHECK(house::platform::list_folder("relative", 100U, entries) == takt::Status::kInvalidArgument);
    CHECK(house::platform::list_folder(base + "/sub/../sub", 100U, entries) == takt::Status::kInvalidArgument);
}

TEST_CASE(list_folder_stops_at_the_limit) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    for (const char* const name : {"a", "b", "c"}) {
        REQUIRE(::mkdir((base + "/" + name).c_str(), 0700) == 0);
    }
    std::vector<FolderEntry> entries{};
    CHECK(house::platform::list_folder(base, 2U, entries) == takt::Status::kResourceLimit);
    CHECK(entries.size() == 2U);
    CHECK(house::platform::list_folder(base, 3U, entries) == takt::Status::kOk);
    CHECK(entries.size() == 3U);
    CHECK(house::platform::list_folder(base, 0U, entries) == takt::Status::kResourceLimit);
    CHECK(entries.empty());
}
