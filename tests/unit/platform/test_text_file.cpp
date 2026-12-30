// Reading and saving a file the editor edits: only a regular file, never through a link or a FIFO; a new file made on
// the first save; the mode kept; hard links kept; nothing written over a file that changed since it was read.

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

#include "platform/expected.hpp"
#include "platform/raw_terminal.hpp"
#include "platform/text_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using house::Expected;
using house::platform::FileIdentity;
using house::platform::TextFile;
using takt::Status;

[[nodiscard]] bool write_text(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    if (ok) {
        ok = (std::fwrite(text.data(), 1U, text.size(), stream) == text.size());
        ok = (std::fclose(stream) == 0) && ok;
    }
    return ok;
}

/// The entries of @p folder, "." and ".." left out.
[[nodiscard]] std::size_t entries(const std::string& folder) {
    DIR* const stream{::opendir(folder.c_str())};
    std::size_t count{0U};
    if (stream == nullptr) {
        return count;
    }
    for (const dirent* entry{::readdir(stream)}; entry != nullptr;  // NOLINT(concurrency-mt-unsafe): own stream
         entry = ::readdir(stream)) {                               // NOLINT(concurrency-mt-unsafe): own stream
        const std::string name{static_cast<const char*>(entry->d_name)};
        count += ((name == ".") || (name == "..")) ? 0U : 1U;
    }
    static_cast<void>(::closedir(stream));
    return count;
}

[[nodiscard]] std::string read_back(const std::string& path) {
    const Expected<TextFile> file{house::platform::read_text_file(path, 1024U)};
    return file.has_value() ? file.value().content : std::string{"<unreadable>"};
}

}  // namespace

TEST_CASE(text_file_reads_a_regular_file_and_a_missing_one) {
    const test::TempDirectory folder{};
    const std::string path{folder.path() + "/notes.txt"};
    REQUIRE(write_text(path, "hello\n"));
    const Expected<TextFile> file{house::platform::read_text_file(path, 1024U)};
    REQUIRE(file.has_value());
    CHECK(file.value().content == "hello\n");
    CHECK(file.value().identity.exists);
    CHECK(file.value().identity.writable);
    const Expected<TextFile> missing{house::platform::read_text_file(folder.path() + "/new.txt", 1024U)};
    REQUIRE(missing.has_value());
    CHECK(!missing.value().identity.exists);
    CHECK(missing.value().content.empty());
    CHECK(house::platform::read_text_file(folder.path() + "/no/such/new.txt", 1024U).status() == Status::kNotFound);
    CHECK(house::platform::read_text_file("relative.txt", 1024U).status() == Status::kInvalidArgument);
    CHECK(house::platform::read_text_file(path, 3U).status() == Status::kResourceLimit);
}

TEST_CASE(text_file_refuses_links_fifos_and_folders) {
    const test::TempDirectory folder{};
    const std::string target{folder.path() + "/target.txt"};
    REQUIRE(write_text(target, "secret\n"));
    REQUIRE(::symlink(target.c_str(), (folder.path() + "/link.txt").c_str()) == 0);
    CHECK(house::platform::read_text_file(folder.path() + "/link.txt", 1024U).status() == Status::kPermissionDenied);
    REQUIRE(::mkfifo((folder.path() + "/fifo").c_str(), 0600) == 0);
    CHECK(house::platform::read_text_file(folder.path() + "/fifo", 1024U).status() == Status::kPermissionDenied);
    CHECK(house::platform::read_text_file(folder.path(), 1024U).status() == Status::kPermissionDenied);
    // Saving to the link's name is refused too: the link and its target stay as they were.
    const FileIdentity none{};
    CHECK(house::platform::save_text_file(folder.path() + "/link.txt", "x", none, true) == Status::kPermissionDenied);
    CHECK(read_back(target) == "secret\n");
}

TEST_CASE(text_file_saves_a_new_file_and_keeps_an_existing_ones_mode) {
    const test::TempDirectory folder{};
    const std::string path{folder.path() + "/new.txt"};
    const Expected<TextFile> missing{house::platform::read_text_file(path, 1024U)};
    REQUIRE(missing.has_value());
    CHECK(house::platform::save_text_file(path, "first\n", missing.value().identity, false) == Status::kOk);
    CHECK(read_back(path) == "first\n");
    // A new file saved again with the identity of "missing" is refused: it exists now.
    CHECK(house::platform::save_text_file(path, "x", missing.value().identity, false) == Status::kAlreadyExists);

    REQUIRE(::chmod(path.c_str(), 0640) == 0);
    const Expected<TextFile> opened{house::platform::read_text_file(path, 1024U)};
    REQUIRE(opened.has_value());
    CHECK(house::platform::save_text_file(path, "second\n", opened.value().identity, false) == Status::kOk);
    CHECK(read_back(path) == "second\n");
    struct stat info{};
    REQUIRE(::stat(path.c_str(), &info) == 0);
    CHECK((info.st_mode & 07777U) == 0640U);
    CHECK(entries(folder.path()) == 1U);  // no temporary file is left beside it
}

TEST_CASE(text_file_does_not_overwrite_a_file_that_changed_unless_told) {
    const test::TempDirectory folder{};
    const std::string path{folder.path() + "/config"};
    REQUIRE(write_text(path, "mine\n"));
    const Expected<TextFile> opened{house::platform::read_text_file(path, 1024U)};
    REQUIRE(opened.has_value());
    REQUIRE(write_text(path, "someone else's, longer\n"));  // changed meanwhile
    CHECK(house::platform::save_text_file(path, "edited\n", opened.value().identity, false) == Status::kAlreadyExists);
    CHECK(read_back(path) == "someone else's, longer\n");
    CHECK(house::platform::save_text_file(path, "edited\n", opened.value().identity, true) == Status::kOk);
    CHECK(read_back(path) == "edited\n");
}

TEST_CASE(text_file_keeps_hard_links_together) {
    const test::TempDirectory folder{};
    const std::string path{folder.path() + "/a"};
    const std::string other{folder.path() + "/b"};
    REQUIRE(write_text(path, "shared\n"));
    REQUIRE(::link(path.c_str(), other.c_str()) == 0);
    const Expected<TextFile> opened{house::platform::read_text_file(path, 1024U)};
    REQUIRE(opened.has_value());
    CHECK(opened.value().identity.links == 2U);
    CHECK(house::platform::save_text_file(path, "changed for both\n", opened.value().identity, false) == Status::kOk);
    CHECK(read_back(other) == "changed for both\n");  // written in place: still one file
}

TEST_CASE(raw_terminal_refuses_what_is_not_a_terminal) {
    house::platform::RawTerminal terminal{};
    const test::TempDirectory folder{};
    const std::string path{folder.path() + "/plain"};
    REQUIRE(write_text(path, ""));
    std::FILE* const stream{std::fopen(path.c_str(), "r")};
    REQUIRE(stream != nullptr);
    CHECK(terminal.enter(::fileno(stream), ::fileno(stream)) == Status::kInvalidArgument);
    std::uint32_t rows{0U};
    std::uint32_t columns{0U};
    CHECK(!house::platform::terminal_size(::fileno(stream), rows, columns));
    std::string bytes{};
    CHECK(house::platform::read_input(::fileno(stream), std::chrono::milliseconds{10}, 16U, bytes) ==
          Status::kDisconnected);  // a plain file at its end
    static_cast<void>(std::fclose(stream));
}
