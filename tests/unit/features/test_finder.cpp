// find-files: the user folders, the copy to keep, and whole searches in the test's own temporary folder (large, old
// and duplicate files, hidden ones, hard links, links never followed, the lists cut to `top`). It only reads.

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include "core/model/context.hpp"
#include "features/finder/finder.hpp"
#include "features/finder/finder_format.hpp"
#include "features/finder/finder_items.hpp"
#include "platform/users.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::finder::DuplicateSet;
using house::finder::FindOptions;
using house::finder::FindResult;
using house::finder::FoundFile;

namespace {

constexpr std::int64_t kNow{1800000000};  // fixed "now" of the searches
constexpr std::int64_t kDay{86400};

[[nodiscard]] bool write_file(const std::string& path, const std::string& content, const std::int64_t mtime) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    if (stream == nullptr) {
        return false;
    }
    const std::size_t written{std::fwrite(content.data(), 1U, content.size(), stream)};
    if ((std::fclose(stream) != 0) || (written != content.size())) {
        return false;
    }
    const std::array<struct timespec, 2U> times{
        {{static_cast<std::time_t>(mtime), 0}, {static_cast<std::time_t>(mtime), 0}}};
    return ::utimensat(AT_FDCWD, path.c_str(), times.data(), 0) == 0;
}

[[nodiscard]] std::string content_of(const std::size_t size, const char fill) {
    std::string content{};
    content.assign(size, fill);
    return content;
}

[[nodiscard]] FindOptions options_for(const std::string& folder) {
    FindOptions options{};
    options.folders.push_back(folder);
    options.large_bytes = 20000U;
    options.min_bytes = 1000U;
    options.old_days = 365U;
    options.now = kNow;
    return options;
}

[[nodiscard]] std::vector<std::string> paths_of(const std::vector<FoundFile>& files) {
    std::vector<std::string> paths{};
    paths.reserve(files.size());
    for (const FoundFile& file : files) {
        paths.push_back(file.path);
    }
    return paths;
}

[[nodiscard]] FoundFile file(const std::string& path, const std::int64_t mtime) {
    FoundFile found{};
    found.path = path;
    found.mtime = mtime;
    return found;
}

}  // namespace

TEST_CASE(default_folders_follow_user_dirs_and_skip_the_home) {
    house::platform::Variables variables{};
    variables["XDG_DOWNLOAD_DIR"] = "/home/u/Téléchargements";
    variables["XDG_DESKTOP_DIR"] = "/home/u";  // turned off: user-dirs points it at the home
    variables["XDG_MUSIC_DIR"] = "/home/u/Téléchargements";
    house::platform::UserEnvironment environment{};
    environment.home = "/home/u";
    environment.variables = variables;
    const std::vector<std::string> folders{house::finder::default_folders(environment)};
    CHECK(folders == (std::vector<std::string>{"/home/u/Téléchargements", "/home/u/Documents", "/home/u/Pictures",
                                               "/home/u/Videos"}));
}

TEST_CASE(keeper_is_the_oldest_then_the_shortest_path_then_the_first_name) {
    CHECK(house::finder::keeper_index({file("/a/new", 20), file("/a/old", 10), file("/a/x", 30)}) == 1U);
    CHECK(house::finder::keeper_index({file("/a/longer", 10), file("/a/b", 10)}) == 1U);
    CHECK(house::finder::keeper_index({file("/a/d", 10), file("/a/c", 10)}) == 1U);
    CHECK(house::finder::keeper_index({file("/a/only", 10)}) == 0U);
}

TEST_CASE(find_files_lists_large_old_and_duplicate_files) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(::mkdir((base + "/sub").c_str(), 0700) == 0);
    REQUIRE(write_file(base + "/large", content_of(30000U, 'L'), kNow));
    REQUIRE(write_file(base + "/old", content_of(5000U, 'O'), kNow - (400 * kDay)));
    REQUIRE(write_file(base + "/tiny-old", content_of(10U, 'T'), kNow - (400 * kDay)));
    REQUIRE(write_file(base + "/copy-new", content_of(8000U, 'D'), kNow));
    REQUIRE(write_file(base + "/sub/copy-old", content_of(8000U, 'D'), kNow - kDay));
    REQUIRE(write_file(base + "/same-size", content_of(8000U, 'E'), kNow));
    const FindOptions options{options_for(base)};
    const FindResult result{house::finder::find_files(options)};
    CHECK(result.folders == (std::vector<std::string>{base}));
    CHECK(result.missing.empty());
    CHECK(result.files == 6U);
    CHECK(paths_of(result.large) == (std::vector<std::string>{base + "/large"}));
    CHECK(paths_of(result.old) == (std::vector<std::string>{base + "/old"}));
    REQUIRE(result.duplicates.size() == 1U);
    const DuplicateSet& set{result.duplicates[0]};
    CHECK(paths_of(set.copies) == (std::vector<std::string>{base + "/sub/copy-old", base + "/copy-new"}));
    CHECK(set.reclaimable == set.copies[1].bytes);
    CHECK(result.reclaimable == set.reclaimable);
    CHECK(result.errors == 0U);
    CHECK(!result.cancelled);
    const std::string text{house::finder::render_text(result, options)};
    CHECK(text.find("Keep (oldest): " + base + "/sub/copy-old") != std::string::npos);
    CHECK(text.find("Nothing was changed.") != std::string::npos);
    const std::string json{house::finder::render_json(result, options)};
    CHECK(json.find("\"schema\": 1") != std::string::npos);
    CHECK(json.find("\"keep\": { \"path\": \"" + base + "/sub/copy-old\"") != std::string::npos);
}

TEST_CASE(find_files_asks_only_for_the_chosen_lists) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(write_file(base + "/large", content_of(30000U, 'L'), kNow - (400 * kDay)));
    REQUIRE(write_file(base + "/copy", content_of(30000U, 'L'), kNow));
    FindOptions options{options_for(base)};
    options.large = false;
    options.old = false;
    const FindResult result{house::finder::find_files(options)};
    CHECK(result.large.empty());
    CHECK(result.old.empty());
    CHECK(result.duplicates.size() == 1U);
}

TEST_CASE(find_files_leaves_hidden_files_out_unless_asked) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(::mkdir((base + "/.cache").c_str(), 0700) == 0);
    REQUIRE(write_file(base + "/.cache/big", content_of(30000U, 'H'), kNow));
    REQUIRE(write_file(base + "/.hidden", content_of(30000U, 'I'), kNow));
    FindOptions options{options_for(base)};
    const FindResult without{house::finder::find_files(options)};
    CHECK(without.large.empty());
    options.hidden = true;
    const FindResult with{house::finder::find_files(options)};
    CHECK(paths_of(with.large) == (std::vector<std::string>{base + "/.cache/big", base + "/.hidden"}));
}

TEST_CASE(find_files_counts_a_hard_link_once_and_never_follows_a_link) {
    const test::TempDirectory folder{};
    const test::TempDirectory elsewhere{};
    const std::string& base{folder.path()};
    REQUIRE(write_file(base + "/file", content_of(30000U, 'L'), kNow));
    REQUIRE(::link((base + "/file").c_str(), (base + "/hard").c_str()) == 0);
    REQUIRE(write_file(elsewhere.path() + "/outside", content_of(30000U, 'L'), kNow));
    REQUIRE(::symlink((elsewhere.path() + "/outside").c_str(), (base + "/symlink").c_str()) == 0);
    REQUIRE(::symlink(elsewhere.path().c_str(), (base + "/folder-link").c_str()) == 0);
    const FindResult result{house::finder::find_files(options_for(base))};
    CHECK(result.files == 1U);
    REQUIRE(result.large.size() == 1U);
    CHECK(result.large[0].links == 2U);
    CHECK(result.duplicates.empty());  // two names of one file are not two copies
}

TEST_CASE(find_files_cuts_the_lists_to_top_but_counts_everything) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    for (std::size_t index{0U}; index < 4U; ++index) {
        const std::string name{base + "/large" + std::to_string(index)};
        REQUIRE(write_file(name, content_of(20000U + (index * 1000U), 'L'), kNow));
        REQUIRE(write_file(name + "-copy", content_of(20000U + (index * 1000U), 'L'), kNow));
    }
    FindOptions options{options_for(base)};
    options.top = 2U;
    const FindResult result{house::finder::find_files(options)};
    CHECK(result.large.size() == 2U);
    CHECK(result.large_total == 8U);
    CHECK(result.duplicates.size() == 2U);
    CHECK(result.duplicate_total == 4U);
    REQUIRE(result.duplicates.size() == 2U);
    CHECK(result.duplicates[0].reclaimable >= result.duplicates[1].reclaimable);
    CHECK(result.reclaimable > (result.duplicates[0].reclaimable + result.duplicates[1].reclaimable));
}

TEST_CASE(find_files_reports_a_missing_folder) {
    const test::TempDirectory folder{};
    FindOptions options{options_for(folder.path() + "/nope")};
    options.folders.push_back(folder.path());
    const FindResult result{house::finder::find_files(options)};
    CHECK(result.missing == (std::vector<std::string>{folder.path() + "/nope"}));
    CHECK(result.folders == (std::vector<std::string>{folder.path()}));
}

namespace {

[[nodiscard]] house::core::ItemOwner owner_of(const std::string& home) {
    house::core::ItemOwner owner{};
    owner.user = "tester";
    owner.uid = house::platform::current_identity().effective_uid;
    owner.home = home;
    return owner;
}

[[nodiscard]] FoundFile found(const std::string& path, const std::uint64_t size) {
    FoundFile file{};
    file.path = path;
    file.identity.size = size;
    file.mtime = kNow;
    return file;
}

/// A catalog with one target user, "tester", whose home is @p home: what resolving an owned item's paths needs.
struct Owned final {
    house::core::CatalogContext catalog;
    house::core::EngineContext context;

    explicit Owned(const std::string& home) {
        catalog.identity = house::platform::current_identity();
        house::core::TargetUser user{};
        user.account.name = "tester";
        user.account.uid = catalog.identity.effective_uid;
        user.account.home = home;
        house::Expected<house::platform::UserEnvironment> environment{
            house::platform::make_user_environment("tester", home, house::platform::Variables{}, "")};
        CHECK(environment.has_value());
        user.environment = environment.take();
        catalog.users.push_back(std::move(user));
        context.catalog = &catalog;
        context.now_unix = kNow;
    }
};

}  // namespace

TEST_CASE(finder_items_never_name_the_kept_copy_and_each_file_once) {
    FindResult result{};
    result.large = {found("/h/big.iso", 900U), found("/h/keep.mkv", 800U), found("/h/both.bin", 700U),
                    found("/h/star*.bin", 600U)};
    result.old = {found("/h/both.bin", 700U), found("/h/old.txt", 10U), found("/h/copy.mkv", 800U)};
    DuplicateSet set{};
    set.copies = {found("/h/keep.mkv", 800U), found("/h/copy.mkv", 800U), found("/h/$odd.mkv", 800U)};
    result.duplicates = {set};
    const std::vector<house::core::Item> items{house::finder::make_items(result, owner_of("/h"))};
    std::vector<std::string> paths{};
    for (const house::core::Item& item : items) {
        CHECK(item.group == house::core::Group::kPersonal);
        CHECK(!item.checked_by_default);
        CHECK(item.recyclable && item.trash_first);
        CHECK(!item.count_in_total);
        CHECK(item.has_owner);
        CHECK(house::core::is_valid_item_id(item.id));
        for (const std::string& path : item.paths) {
            paths.push_back(path);
        }
    }
    // keep.mkv is kept, so it is no large item; copy.mkv is in the set, not an old item; both.bin is large, not old;
    // paths with wildcards or variables are left out.
    CHECK(paths == (std::vector<std::string>{"/h/big.iso", "/h/both.bin", "/h/old.txt", "/h/copy.mkv"}));
    REQUIRE(items.size() == 4U);
    CHECK(items[3].action.id == "remove-copies");
    REQUIRE(items[3].action.parameters.text("keep") != nullptr);
    CHECK(*items[3].action.parameters.text("keep") == "/h/keep.mkv");
    CHECK(items[0].id == "personal.finder.large." + house::finder::path_key("/h/big.iso") + "@tester");
    CHECK(house::finder::path_key("/h/big.iso") == house::finder::path_key("/h/big.iso"));
    CHECK(house::finder::path_key("/h/big.iso") != house::finder::path_key("/h/big.isp"));
    CHECK(house::finder::path_key("/h/big.iso").size() == 16U);
}

TEST_CASE(remove_copies_checks_its_parameters) {
    const house::finder::RemoveCopiesAction action{};
    house::core::Item item{};
    item.paths = {"/h/copy"};
    item.action.parameters.set("keep", "/h/keep");
    CHECK(action.validate(item) == takt::Status::kOk);
    item.paths = {"/h/keep"};
    CHECK(action.validate(item) == takt::Status::kInvalidArgument);  // the kept file is never a path
    item.paths = {"/h/c*"};
    CHECK(action.validate(item) == takt::Status::kInvalidArgument);
    item.paths = {"/h/copy"};
    item.action.parameters.set("keep", "relative");
    CHECK(action.validate(item) == takt::Status::kInvalidArgument);
    house::core::Item no_keep{};
    no_keep.paths = {"/h/copy"};
    CHECK(action.validate(no_keep) == takt::Status::kInvalidArgument);
}

TEST_CASE(remove_copies_plans_only_copies_still_equal_to_the_kept_file) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(write_file(base + "/keep", content_of(5000U, 'K'), kNow - kDay));
    REQUIRE(write_file(base + "/same", content_of(5000U, 'K'), kNow));
    REQUIRE(write_file(base + "/changed", content_of(5000U, 'X'), kNow));
    REQUIRE(::link((base + "/keep").c_str(), (base + "/link-to-keep").c_str()) == 0);
    const Owned owned{base};
    const house::finder::RemoveCopiesAction action{};
    house::core::Item item{};
    item.id = "personal.finder.duplicates.x@tester";
    item.paths = {base + "/same", base + "/changed", base + "/gone", base + "/link-to-keep"};
    item.action.parameters.set("keep", base + "/keep");
    item.has_owner = true;
    item.owner = owner_of(base);
    REQUIRE(action.validate(item) == takt::Status::kOk);
    const house::Expected<house::core::ItemPlan> plan{action.plan(item, owned.context)};
    REQUIRE(plan.has_value());
    REQUIRE(plan.value().roots.size() == 1U);
    CHECK(plan.value().roots[0].path == base + "/same");
    CHECK(plan.value().roots[0].action == house::core::RootAction::kDelete);
    std::vector<std::string> skipped{};
    for (const house::core::Skipped& skip : plan.value().skipped) {
        skipped.push_back(skip.path);
    }
    CHECK(std::find(skipped.begin(), skipped.end(), base + "/changed") != skipped.end());
    CHECK(std::find(skipped.begin(), skipped.end(), base + "/link-to-keep") != skipped.end());

    // Without the kept file nothing is removed: the copies could be the last ones.
    REQUIRE(::unlink((base + "/keep").c_str()) == 0);
    REQUIRE(::unlink((base + "/link-to-keep").c_str()) == 0);
    const house::Expected<house::core::ItemPlan> orphan{action.plan(item, owned.context)};
    REQUIRE(orphan.has_value());
    CHECK(orphan.value().roots.empty());
}
