// List-all over folders the test makes in its own temporary folder: kinds by extension and by first bytes, categories
// from hand-made catalog items, totals, and what is never opened. It only reads.

#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "core/model/item_builder.hpp"
#include "features/list_all/list_all.hpp"
#include "features/list_all/list_all_format.hpp"
#include "platform/fs_delete.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace list_all = house::list_all;
namespace core = house::core;

namespace {

[[nodiscard]] bool make_file(const std::string& path, const std::string& content) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    if (stream == nullptr) {
        return false;
    }
    const std::size_t written{std::fwrite(content.data(), 1U, content.size(), stream)};
    return (std::fclose(stream) == 0) && (written == content.size());
}

[[nodiscard]] std::uint64_t disk(const std::string& path) {
    struct stat info{};
    return (::lstat(path.c_str(), &info) == 0) ? (static_cast<std::uint64_t>(info.st_blocks) * 512U) : 0U;
}

[[nodiscard]] core::Item make_item(const std::string& id, const core::Group group, const std::string& path) {
    return core::ItemBuilder{id, id, group}.action("delete").probe("size").path(path).take();
}

/// What the callback saw of an entry (the callback's view is gone when it returns).
struct Seen final {
    std::string category;
    std::string item;
    list_all::FileKind kind{list_all::FileKind::kOther};
    house::platform::EntryKind type{house::platform::EntryKind::kFile};
    bool counted{true};
};

/// base/ pip/ (a.log, sub/b.txt)  keep/ (c.png, hl, hl2 = hard link of hl)  wild/x/Cache/f  run (ELF)  script (#!)
///       data  empty  fifo  link -> keep
struct Fixture final {
    test::TempDirectory folder;
    std::string base;

    Fixture() {
        const house::Expected<std::string> real{house::platform::real_path_of(folder.path())};
        CHECK(real.has_value());
        base = real.value();
        for (const char* const name : {"/pip", "/pip/sub", "/keep", "/wild", "/wild/x", "/wild/x/Cache"}) {
            CHECK(::mkdir((base + name).c_str(), 0700) == 0);
        }
        CHECK(make_file(base + "/pip/a.log", "log line\n"));
        CHECK(make_file(base + "/pip/sub/b.txt", "text\n"));
        CHECK(make_file(base + "/keep/c.png", "not really a picture"));
        CHECK(make_file(base + "/keep/hl", "linked"));
        CHECK(::link((base + "/keep/hl").c_str(), (base + "/keep/hl2").c_str()) == 0);
        CHECK(make_file(base + "/wild/x/Cache/f", "cached"));
        CHECK(make_file(base + "/run", std::string{"\x7f"
                                                   "ELF....."}));
        CHECK(make_file(base + "/script", "#!/bin/sh\necho\n"));
        CHECK(make_file(base + "/data", "hello"));
        CHECK(make_file(base + "/empty", ""));
        CHECK(::mkfifo((base + "/fifo").c_str(), 0600) == 0);
        CHECK(::symlink((base + "/keep").c_str(), (base + "/link").c_str()) == 0);
    }
};

}  // namespace

TEST_CASE(list_all_kinds_by_extension) {
    using list_all::FileKind;
    CHECK(list_all::kind_by_name("photo.JPG") == FileKind::kImage);
    CHECK(list_all::kind_by_name("movie.mkv") == FileKind::kVideo);
    CHECK(list_all::kind_by_name("song.Flac") == FileKind::kAudio);
    CHECK(list_all::kind_by_name("notes.pdf") == FileKind::kDocument);
    CHECK(list_all::kind_by_name("backup.tar.gz") == FileKind::kArchive);
    CHECK(list_all::kind_by_name("app.deb") == FileKind::kArchive);
    CHECK(list_all::kind_by_name("disk.qcow2") == FileKind::kDiskImage);
    CHECK(list_all::kind_by_name("Editor.AppImage") == FileKind::kProgram);
    CHECK(list_all::kind_by_name("main.cpp") == FileKind::kCode);
    CHECK(list_all::kind_by_name("run.sh") == FileKind::kCode);
    CHECK(list_all::kind_by_name("syslog.log") == FileKind::kLogOrTemp);
    CHECK(list_all::kind_by_name("draft.txt~") == FileKind::kLogOrTemp);
    CHECK(list_all::kind_by_name("clip.ts") == FileKind::kVideo);  // listed before TypeScript's kind
    CHECK(list_all::kind_by_name("something.zzz") == FileKind::kOther);
    // A version number after the extension is skipped.
    CHECK(list_all::kind_by_name("libc.so.6") == FileKind::kProgram);
    CHECK(list_all::kind_by_name("libfoo.so.1.2.3") == FileKind::kProgram);
    CHECK(list_all::kind_by_name("auth.log.2") == FileKind::kLogOrTemp);
    // No extension, or only a number or a leading dot: the first bytes decide.
    CHECK(!list_all::kind_by_name("Makefile").has_value());
    CHECK(!list_all::kind_by_name(".bashrc").has_value());
    CHECK(!list_all::kind_by_name("python3.8").has_value());
    CHECK(!list_all::kind_by_name("name.").has_value());
    CHECK(!list_all::kind_by_name("").has_value());
}

TEST_CASE(list_all_kinds_by_first_bytes) {
    using list_all::FileKind;
    CHECK(list_all::kind_by_head(std::string{"\x7f"
                                             "ELF\x02"}) == FileKind::kProgram);
    CHECK(list_all::kind_by_head("#!/bin/sh") == FileKind::kScript);
    CHECK(list_all::kind_by_head("#!") == FileKind::kScript);
    CHECK(list_all::kind_by_head("#") == FileKind::kOther);
    CHECK(list_all::kind_by_head("\x7f"
                                 "EL") == FileKind::kOther);
    CHECK(list_all::kind_by_head("") == FileKind::kOther);
}

TEST_CASE(list_all_lists_every_entry_with_category_kind_and_totals) {
    const Fixture fixture{};
    const std::string& base{fixture.base};
    const std::vector<core::Item> items{
        make_item("test.pip", core::Group::kSafe, base + "/pip"),
        make_item("test.sub", core::Group::kDeveloper, base + "/pip/sub"),
        make_item("test.png", core::Group::kSystem, base + "/keep/c.png"),
        make_item("test.wild", core::Group::kPersonal, base + "/wild/*/Cache"),
        make_item("test.ref", core::Group::kReference, base),
    };
    const list_all::CategoryIndex index{items, {}};
    std::map<std::string, Seen> seen{};
    list_all::ListOptions options{};
    options.on_entry = [&seen](const list_all::ListEntry& entry) {
        Seen& one{seen[std::string{entry.path}]};
        one.category = std::string{entry.category};
        one.item = (entry.item != nullptr) ? entry.item->id : std::string{};
        one.kind = entry.kind;
        one.type = entry.type;
        one.counted = entry.counted;
    };
    list_all::Totals totals{};
    REQUIRE(list_all::list_all(base, index, options, totals) == takt::Status::kOk);

    CHECK(seen[base].category == "none");  // the reference item is left out of the categories
    CHECK(seen[base].kind == list_all::FileKind::kFolder);
    CHECK(seen[base + "/pip"].category == "safe");
    CHECK(seen[base + "/pip/a.log"].category == "safe");
    CHECK(seen[base + "/pip/a.log"].kind == list_all::FileKind::kLogOrTemp);
    CHECK(seen[base + "/pip/sub"].item == "test.sub");  // the deepest item wins
    CHECK(seen[base + "/pip/sub/b.txt"].category == "developer");
    CHECK(seen[base + "/pip/sub/b.txt"].kind == list_all::FileKind::kDocument);
    CHECK(seen[base + "/keep"].category == "none");
    CHECK(seen[base + "/keep/c.png"].category == "system");
    CHECK(seen[base + "/keep/c.png"].kind == list_all::FileKind::kImage);
    CHECK(seen[base + "/wild/x"].category == "none");
    CHECK(seen[base + "/wild/x/Cache"].category == "personal");
    CHECK(seen[base + "/wild/x/Cache/f"].category == "personal");
    CHECK(seen[base + "/run"].kind == list_all::FileKind::kProgram);
    CHECK(seen[base + "/script"].kind == list_all::FileKind::kScript);
    CHECK(seen[base + "/data"].kind == list_all::FileKind::kOther);
    CHECK(seen[base + "/empty"].kind == list_all::FileKind::kOther);
    CHECK(seen[base + "/fifo"].kind == list_all::FileKind::kOther);
    CHECK(seen[base + "/fifo"].type == house::platform::EntryKind::kOther);
    CHECK(seen[base + "/link"].type == house::platform::EntryKind::kLink);
    // The two names of the hard link are both listed; only one is counted.
    CHECK(seen[base + "/keep/hl"].counted != seen[base + "/keep/hl2"].counted);

    // base, pip, sub, keep, wild, x, Cache; a.log, b.txt, c.png, hl, hl2, f, run, script, data, empty, fifo, link.
    CHECK(totals.all.folders == 7U);
    CHECK(totals.all.files == 12U);
    CHECK(seen.size() == 19U);
    CHECK(totals.errors == 0U);
    CHECK(!totals.cancelled);
    std::uint64_t bytes{0U};
    for (const char* const name : {"/pip/a.log", "/pip/sub/b.txt", "/keep/c.png", "/keep/hl", "/wild/x/Cache/f", "/run",
                                   "/script", "/data", "/empty", "/fifo", "/link"}) {
        bytes += disk(base + name);
    }
    CHECK(totals.all.bytes == bytes);
    CHECK(totals.by_kind[static_cast<std::size_t>(list_all::FileKind::kFolder)].folders == 7U);
    CHECK(totals.by_kind[static_cast<std::size_t>(list_all::FileKind::kProgram)].files == 1U);
    CHECK(totals.by_kind[static_cast<std::size_t>(list_all::FileKind::kScript)].files == 1U);
    CHECK(totals.by_kind[static_cast<std::size_t>(list_all::FileKind::kImage)].files == 1U);
    const list_all::Tally& safe{totals.by_category[0U]};  // kAllGroups starts with safe
    CHECK(list_all::category_key_at(0U) == "safe");
    CHECK(safe.files == 1U);
    CHECK(safe.folders == 1U);
    CHECK(safe.bytes == disk(base + "/pip/a.log"));
    CHECK(list_all::category_key_at(totals.by_category.size() - 1U) == "none");
    const list_all::Tally& none{totals.by_category[totals.by_category.size() - 1U]};
    CHECK(none.folders == 4U);  // base, keep, wild, x
    REQUIRE(totals.by_item.size() == 4U);
    std::uint64_t item_files{0U};
    for (const list_all::ItemTotal& item : totals.by_item) {
        item_files += item.tally.files;
    }
    CHECK(item_files == 4U);  // a.log, b.txt, c.png, f
}

TEST_CASE(list_all_stops_when_cancelled) {
    const Fixture fixture{};
    const std::vector<core::Item> items{};
    const list_all::CategoryIndex index{items, {}};
    const std::atomic<bool> cancel{true};
    list_all::ListOptions options{};
    options.cancel = &cancel;
    list_all::Totals totals{};
    const takt::Status status{list_all::list_all(fixture.base, index, options, totals)};
    CHECK(((status == takt::Status::kInterrupted) || totals.cancelled));
}

TEST_CASE(list_all_refuses_a_path_that_is_no_folder) {
    const Fixture fixture{};
    const std::vector<core::Item> items{};
    const list_all::CategoryIndex index{items, {}};
    list_all::Totals totals{};
    CHECK(list_all::list_all(fixture.base + "/data", index, {}, totals) == takt::Status::kNotFound);
    CHECK(list_all::list_all("relative", index, {}, totals) == takt::Status::kInvalidArgument);
}

TEST_CASE(list_all_renders_one_line_per_entry_and_for_the_totals) {
    const Fixture fixture{};
    const std::vector<core::Item> items{make_item("test.pip", core::Group::kSafe, fixture.base + "/pip")};
    const list_all::CategoryIndex index{items, {}};
    std::vector<std::string> text{};
    std::vector<std::string> json{};
    list_all::ListOptions options{};
    options.on_entry = [&](const list_all::ListEntry& entry) {
        text.push_back(list_all::render_entry_text(entry));
        json.push_back(list_all::render_entry_json(entry));
    };
    list_all::Totals totals{};
    REQUIRE(list_all::list_all(fixture.base, index, options, totals) == takt::Status::kOk);
    REQUIRE(json.size() == 19U);
    for (const std::string& line : json) {
        CHECK(line.find('\n') == std::string::npos);
        CHECK(line.rfind("{\"type\":\"entry\",\"path\":\"", 0U) == 0U);
    }
    bool found{false};
    for (const std::string& line : json) {
        found = found || (line.find(std::string{R"("path":")"} + fixture.base + "/pip/a.log\"") != std::string::npos);
        if (line.find("/pip/a.log") != std::string::npos) {
            CHECK(line.find("\"kind\":\"log-temp\"") != std::string::npos);
            CHECK(line.find("\"category\":\"safe\"") != std::string::npos);
            CHECK(line.find("\"item\":\"test.pip\"") != std::string::npos);
        }
    }
    CHECK(found);
    const std::string totals_json{list_all::render_totals_json(fixture.base, totals)};
    CHECK(totals_json.find('\n') == std::string::npos);
    CHECK(totals_json.rfind("{\"type\":\"totals\",\"schema\":1,", 0U) == 0U);
    CHECK(totals_json.find("\"by_item\":[{\"item\":\"test.pip\"") != std::string::npos);
    const std::string totals_text{list_all::render_totals_text(fixture.base, totals)};
    CHECK(totals_text.find("By category") != std::string::npos);
    CHECK(totals_text.find("none (not in the catalog)") != std::string::npos);
    CHECK(totals_text.find("test.pip") != std::string::npos);
    bool line_has_path{false};
    for (const std::string& line : text) {
        line_has_path =
            line_has_path || (line.find("safe") == 0U && line.find(fixture.base + "/pip/a.log") != std::string::npos);
    }
    CHECK(line_has_path);
}
