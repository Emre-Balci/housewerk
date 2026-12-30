// Comparing files for the duplicate finder: equal and unequal contents, samples that agree while the middle differs,
// and what is never read (a link, a FIFO, a file replaced since the walk).

#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "platform/fs_compare.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::platform::FileIdentity;

namespace {

[[nodiscard]] bool write_file(const std::string& path, const std::string& content) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    if (stream == nullptr) {
        return false;
    }
    const std::size_t written{std::fwrite(content.data(), 1U, content.size(), stream)};
    return (std::fclose(stream) == 0) && (written == content.size());
}

[[nodiscard]] FileIdentity identity_of(const std::string& path) {
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0) {
        return FileIdentity{};
    }
    return FileIdentity{static_cast<std::uint64_t>(info.st_dev), static_cast<std::uint64_t>(info.st_ino),
                        static_cast<std::uint64_t>(info.st_size)};
}

/// Bigger than two samples, so a change in the middle is seen only by the full comparison.
[[nodiscard]] std::string big_content(const char middle) {
    std::string content(house::platform::kSampleBytes * 3U, 'a');
    content[content.size() / 2U] = middle;
    return content;
}

}  // namespace

TEST_CASE(same_contents_tells_equal_files_from_unequal_ones) {
    const test::TempDirectory folder{};
    const std::string a{folder.path() + "/a"};
    const std::string b{folder.path() + "/b"};
    const std::string c{folder.path() + "/c"};
    REQUIRE(write_file(a, big_content('x')));
    REQUIRE(write_file(b, big_content('x')));
    REQUIRE(write_file(c, big_content('y')));
    const std::atomic<bool> cancel{false};
    const takt::Result<bool> equal{house::platform::same_contents(a, identity_of(a), b, identity_of(b), &cancel)};
    REQUIRE(equal.has_value());
    CHECK(equal.value());
    const takt::Result<bool> unequal{house::platform::same_contents(a, identity_of(a), c, identity_of(c), &cancel)};
    REQUIRE(unequal.has_value());
    CHECK(!unequal.value());
}

TEST_CASE(sample_hash_sees_the_ends_and_the_size_but_not_the_middle) {
    const test::TempDirectory folder{};
    const std::string a{folder.path() + "/a"};
    const std::string b{folder.path() + "/b"};
    const std::string shorter{folder.path() + "/short"};
    const std::string small{folder.path() + "/small"};
    REQUIRE(write_file(a, big_content('x')));
    REQUIRE(write_file(b, big_content('y')));
    REQUIRE(write_file(shorter, big_content('x').substr(1U)));
    REQUIRE(write_file(small, "tiny"));
    const takt::Result<std::uint64_t> hash_a{house::platform::sample_hash(a, identity_of(a))};
    const takt::Result<std::uint64_t> hash_b{house::platform::sample_hash(b, identity_of(b))};
    const takt::Result<std::uint64_t> hash_short{house::platform::sample_hash(shorter, identity_of(shorter))};
    const takt::Result<std::uint64_t> hash_small{house::platform::sample_hash(small, identity_of(small))};
    REQUIRE(hash_a.has_value() && hash_b.has_value() && hash_short.has_value() && hash_small.has_value());
    CHECK(hash_a.value() == hash_b.value());
    CHECK(hash_a.value() != hash_short.value());
    CHECK(hash_a.value() != hash_small.value());
}

TEST_CASE(compare_never_reads_a_link_a_fifo_or_a_replaced_file) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(write_file(base + "/real", "abcd"));
    REQUIRE(::symlink((base + "/real").c_str(), (base + "/link").c_str()) == 0);
    REQUIRE(::mkfifo((base + "/fifo").c_str(), 0600) == 0);
    const FileIdentity real{identity_of(base + "/real")};
    CHECK(house::platform::sample_hash(base + "/link", real).status() == takt::Status::kNotFound);
    // A FIFO with no writer: opening it to read without O_NONBLOCK would block here for ever.
    CHECK(house::platform::sample_hash(base + "/fifo", identity_of(base + "/fifo")).status() ==
          takt::Status::kNotFound);
    CHECK(house::platform::sample_hash(base + "/missing", real).status() == takt::Status::kNotFound);
    CHECK(house::platform::sample_hash("relative", real).status() == takt::Status::kInvalidArgument);
    // Replaced since the walk: another inode, or another size, is not the file that was seen.
    REQUIRE(::unlink((base + "/real").c_str()) == 0);
    REQUIRE(write_file(base + "/other", "keep the inode busy"));
    REQUIRE(write_file(base + "/real", "abcd"));
    const FileIdentity now{identity_of(base + "/real")};
    if (now.inode != real.inode) {
        CHECK(house::platform::sample_hash(base + "/real", real).status() == takt::Status::kNotFound);
    }
    FileIdentity grown{now};
    grown.size = 5U;
    CHECK(house::platform::sample_hash(base + "/real", grown).status() == takt::Status::kNotFound);
    const takt::Result<bool> with_link{
        house::platform::same_contents(base + "/real", now, base + "/link", now, nullptr)};
    CHECK(with_link.status() == takt::Status::kNotFound);
}

TEST_CASE(same_contents_stops_when_cancelled) {
    const test::TempDirectory folder{};
    const std::string a{folder.path() + "/a"};
    const std::string b{folder.path() + "/b"};
    REQUIRE(write_file(a, big_content('x')));
    REQUIRE(write_file(b, big_content('x')));
    const std::atomic<bool> cancel{true};
    const takt::Result<bool> result{house::platform::same_contents(a, identity_of(a), b, identity_of(b), &cancel)};
    CHECK(result.status() == takt::Status::kInterrupted);
}
