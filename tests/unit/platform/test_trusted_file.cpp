#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <string>

#include "platform/fs_delete.hpp"
#include "platform/trusted_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::platform::is_root_owned_mode;
using house::platform::read_root_owned_file;

namespace {

[[nodiscard]] bool write_text(const std::string& path, const char* const text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text, stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

}  // namespace

TEST_CASE(root_owned_mode_rules) {
    CHECK(is_root_owned_mode(0U, S_IFREG | 0644U));
    CHECK(is_root_owned_mode(0U, S_IFREG | 0600U));
    CHECK(!is_root_owned_mode(1000U, S_IFREG | 0644U));
    CHECK(!is_root_owned_mode(0U, S_IFREG | 0664U));
    CHECK(!is_root_owned_mode(0U, S_IFREG | 0646U));
    CHECK(!is_root_owned_mode(0U, S_IFIFO | 0644U));
    CHECK(!is_root_owned_mode(0U, S_IFDIR | 0755U));
}

TEST_CASE(root_owned_file_refusals) {
    const test::TempDirectory folder{};
    CHECK(read_root_owned_file(folder.path() + "/missing", 100U).status() == takt::Status::kNotFound);
    CHECK(read_root_owned_file("relative", 100U).status() == takt::Status::kInvalidArgument);

    const std::string file{folder.path() + "/file.json"};
    REQUIRE(write_text(file, "{}"));
    REQUIRE(::chmod(file.c_str(), 0666) == 0);  // writable by others: refused whoever owns it
    CHECK(read_root_owned_file(file, 100U).status() == takt::Status::kPermissionDenied);

    const std::string link{folder.path() + "/link.json"};
    REQUIRE(::symlink("/etc/hostname", link.c_str()) == 0);
    CHECK(read_root_owned_file(link, 100U).status() == takt::Status::kPermissionDenied);

    // A FIFO must neither block the open nor be read.
    const std::string fifo{folder.path() + "/fifo"};
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);
    CHECK(read_root_owned_file(fifo, 100U).status() == takt::Status::kPermissionDenied);

    if (::geteuid() == 0U) {
        // As root (CI's root step) the file is root's: it is read, within its size limit.
        REQUIRE(::chmod(file.c_str(), 0644) == 0);
        const house::Expected<std::string> content{read_root_owned_file(file, 100U)};
        REQUIRE(content.has_value());
        CHECK(content.value() == "{}");
        CHECK(read_root_owned_file(file, 1U).status() == takt::Status::kResourceLimit);
    }
}

TEST_CASE(real_path_resolves_the_folders_but_not_the_last_component) {
    const test::TempDirectory folder{};
    // The temporary folder itself may be reached through a link (/tmp on some systems): compare with its real path.
    const house::Expected<std::string> base{house::platform::real_path_of(folder.path() + "/x")};
    REQUIRE(base.has_value());
    const std::string real_base{base.value().substr(0U, base.value().size() - 2U)};

    REQUIRE(::mkdir((folder.path() + "/real").c_str(), 0700) == 0);
    REQUIRE(::symlink("real", (folder.path() + "/via").c_str()) == 0);
    REQUIRE(::symlink("real", (folder.path() + "/real/self").c_str()) == 0);

    const house::Expected<std::string> through{house::platform::real_path_of(folder.path() + "/via/file")};
    REQUIRE(through.has_value());
    CHECK(through.value() == real_base + "/real/file");
    // A link as the last component stays the link.
    const house::Expected<std::string> last{house::platform::real_path_of(folder.path() + "/via")};
    REQUIRE(last.has_value());
    CHECK(last.value() == real_base + "/via");

    CHECK(house::platform::real_path_of(folder.path() + "/missing/file").status() == takt::Status::kNotFound);
    CHECK(house::platform::real_path_of("relative").status() == takt::Status::kInvalidArgument);
    CHECK(house::platform::real_path_of(folder.path() + "//x").status() == takt::Status::kInvalidArgument);
    const house::Expected<std::string> root{house::platform::real_path_of("/")};
    REQUIRE(root.has_value());
    CHECK(root.value() == "/");
}

TEST_CASE(a_folder_closed_to_us_is_told_apart_from_a_missing_one) {
    const test::TempDirectory folder{};
    const std::string closed{folder.path() + "/closed"};
    REQUIRE(::mkdir(closed.c_str(), 0700) == 0);
    CHECK(!house::platform::folder_closed_to_us(closed));
    CHECK(!house::platform::folder_closed_to_us(folder.path() + "/missing"));
    REQUIRE(::chmod(closed.c_str(), 0) == 0);
    if (::geteuid() != 0U) {  // root may enter any folder (the CI's root run)
        CHECK(house::platform::folder_closed_to_us(closed));
    }
    REQUIRE(::chmod(closed.c_str(), 0700) == 0);  // so the temporary folder can be removed
}
