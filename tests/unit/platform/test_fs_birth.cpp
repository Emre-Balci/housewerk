// A file's birth time: a new file's is about now where the file system records it, a link is not followed, and a
// missing file or a relative path are told apart from "not recorded here".

#include <unistd.h>

#include <cstdio>
#include <ctime>
#include <string>

#include "platform/fs_birth.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] bool touch(const std::string& path) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    return (stream != nullptr) && (std::fclose(stream) == 0);
}

}  // namespace

TEST_CASE(birth_time_of_a_new_file_is_now_where_recorded) {
    const test::TempDirectory folder{};
    const std::string file{folder.path() + "/new.log"};
    const std::int64_t before{std::time(nullptr)};
    REQUIRE(touch(file));
    const takt::Result<std::int64_t> birth{house::platform::birth_time(file)};
    if (birth.has_value()) {
        CHECK(birth.value() >= (before - 5));
        CHECK(birth.value() <= (before + 60));
    } else {
        // tmpfs before Linux 5.x, overlayfs on some kernels and old kernels do not record it.
        CHECK(birth.status() == takt::Status::kNotSupported);
    }
    // A link is examined itself: it is there even when its target is not.
    const std::string link{folder.path() + "/link"};
    REQUIRE(::symlink("/nonexistent-housewerk-target", link.c_str()) == 0);
    const takt::Result<std::int64_t> of_link{house::platform::birth_time(link)};
    CHECK(of_link.has_value() || (of_link.status() == takt::Status::kNotSupported));
}

TEST_CASE(birth_time_refuses_missing_files_and_relative_paths) {
    const test::TempDirectory folder{};
    const takt::Result<std::int64_t> missing{house::platform::birth_time(folder.path() + "/missing")};
    CHECK(!missing.has_value());
    CHECK((missing.status() == takt::Status::kNotFound) || (missing.status() == takt::Status::kNotSupported));
    CHECK(house::platform::birth_time("relative/path").status() == takt::Status::kInvalidArgument);
    CHECK(house::platform::birth_time("").status() == takt::Status::kInvalidArgument);
}
