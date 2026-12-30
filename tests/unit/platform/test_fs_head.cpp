// Reading the first bytes of a file: short files, the limit, and what is never opened (FIFO, link, folder).

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <string>

#include "platform/fs_head.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] bool write_file(const std::string& path, const std::string& content) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    if (stream == nullptr) {
        return false;
    }
    const std::size_t written{std::fwrite(content.data(), 1U, content.size(), stream)};
    return (std::fclose(stream) == 0) && (written == content.size());
}

}  // namespace

TEST_CASE(read_head_reads_at_most_the_count) {
    const test::TempDirectory folder{};
    const std::string path{folder.path() + "/f"};
    REQUIRE(write_file(path, "#!/bin/sh\necho\n"));
    const house::Expected<std::string> two{house::platform::read_head(path, 2U)};
    REQUIRE(two.has_value());
    CHECK(two.value() == "#!");
    const house::Expected<std::string> many{house::platform::read_head(path, 4096U)};
    REQUIRE(many.has_value());
    CHECK(many.value() == "#!/bin/sh\necho\n");
}

TEST_CASE(read_head_of_an_empty_file_is_empty) {
    const test::TempDirectory folder{};
    const std::string path{folder.path() + "/empty"};
    REQUIRE(write_file(path, ""));
    const house::Expected<std::string> head{house::platform::read_head(path, 4U)};
    REQUIRE(head.has_value());
    CHECK(head.value().empty());
}

TEST_CASE(read_head_never_opens_a_fifo_a_link_or_a_folder) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(::mkfifo((base + "/fifo").c_str(), 0600) == 0);
    REQUIRE(write_file(base + "/real", "abcd"));
    REQUIRE(::symlink((base + "/real").c_str(), (base + "/link").c_str()) == 0);
    // A FIFO with no writer: opening it for reading without O_NONBLOCK would block here for ever.
    const house::Expected<std::string> fifo{house::platform::read_head(base + "/fifo", 4U)};
    CHECK(!fifo.has_value());
    CHECK(fifo.status() == takt::Status::kInvalidArgument);
    CHECK(house::platform::read_head(base + "/link", 4U).status() == takt::Status::kNotFound);
    CHECK(house::platform::read_head(base, 4U).status() == takt::Status::kInvalidArgument);
    CHECK(house::platform::read_head(base + "/missing", 4U).status() == takt::Status::kNotFound);
    CHECK(house::platform::read_head("relative", 4U).status() == takt::Status::kInvalidArgument);
}
