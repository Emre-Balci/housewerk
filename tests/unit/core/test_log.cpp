#include <sys/stat.h>

#include <string>
#include <thread>
#include <vector>

#include "core/clock.hpp"
#include "core/store/atomic_file.hpp"
#include "core/store/log.hpp"
#include "store_fixture.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::Log;
using house::core::LogLevel;
using house::core::read_small_file;
using store_test::count_char;
using store_test::exists;

namespace {

[[nodiscard]] std::string content_of(const std::string& path) {
    const auto content{read_small_file(path, 1U << 20U)};
    return content.has_value() ? content.value() : std::string{"<unreadable>"};
}

}  // namespace

TEST_CASE(log_writes_lines_with_time_and_level) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const house::core::ScopedFixedWallClock clock{1796695316};
    Log log{folder.path() + "/logs/deeper"};
    log.write(LogLevel::kInfo, "started");
    log.write(LogLevel::kError, "line one\nline two\r\nthree");
    CHECK(log.failures() == 0U);
    const std::string path{folder.path() + "/logs/deeper/housewerk.log"};
    CHECK(content_of(path) ==
          "2026-12-08T02:01:56Z info started\n2026-12-08T02:01:56Z error line one line two  three\n");
    struct stat info{};
    REQUIRE(::stat(path.c_str(), &info) == 0);
    CHECK((info.st_mode & 07777U) == 0600U);
}

TEST_CASE(log_level_names) {
    CHECK(house::core::log_level_name(LogLevel::kDebug) == "debug");
    CHECK(house::core::log_level_name(LogLevel::kInfo) == "info");
    CHECK(house::core::log_level_name(LogLevel::kWarning) == "warning");
    CHECK(house::core::log_level_name(LogLevel::kError) == "error");
}

TEST_CASE(log_rotates_by_size_and_drops_the_oldest) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    const house::core::ScopedFixedWallClock clock{1796695316};
    // One line is 47 bytes (26 of time and level, 20 of message, the newline): two fit in 130, not three.
    Log log{folder.path(), 130U, 2U};
    for (int index{0}; index < 12; ++index) {
        const std::string number{(index < 10 ? "0" : "") + std::to_string(index)};
        const std::string message{"m" + number + "-padding-padding-"};
        log.write(LogLevel::kInfo, message);
    }
    CHECK(log.failures() == 0U);
    const std::string base{folder.path() + "/housewerk.log"};
    CHECK(exists(base));
    CHECK(exists(base + ".1"));
    CHECK(exists(base + ".2"));
    CHECK(!exists(base + ".3"));
    // Newest in the base file, older ones further on, and the oldest are gone.
    CHECK(content_of(base).find("m11") != std::string::npos);
    CHECK(content_of(base + ".1").find("m09") != std::string::npos);
    CHECK(content_of(base + ".2").find("m07") != std::string::npos);
    const std::string all{content_of(base) + content_of(base + ".1") + content_of(base + ".2")};
    CHECK(all.find("m00") == std::string::npos);
    CHECK(all.find("m11") != std::string::npos);
    for (const std::string& suffix : {std::string{""}, std::string{".1"}, std::string{".2"}}) {
        struct stat info{};
        REQUIRE(::stat((base + suffix).c_str(), &info) == 0);
        CHECK(info.st_size <= 130);
    }
}

TEST_CASE(log_with_keep_zero_starts_again) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    Log log{folder.path(), 100U, 0U};
    for (int index{0}; index < 6; ++index) {
        log.write(LogLevel::kInfo, "some text of a certain length");
    }
    CHECK(exists(folder.path() + "/housewerk.log"));
    CHECK(!exists(folder.path() + "/housewerk.log.1"));
    CHECK(content_of(folder.path() + "/housewerk.log").size() <= 100U);
}

TEST_CASE(log_counts_failures_and_goes_on) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    REQUIRE(store_test::write_text(folder.path() + "/file", "x"));
    // A file where the folder should be.
    Log log{folder.path() + "/file/logs"};
    log.write(LogLevel::kWarning, "lost");
    log.write(LogLevel::kWarning, "lost again");
    CHECK(log.failures() == 2U);
}

TEST_CASE(log_cuts_very_long_messages) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    Log log{folder.path()};
    log.write(LogLevel::kInfo, std::string(100000U, 'x'));
    CHECK(content_of(folder.path() + "/housewerk.log").size() < 5000U);
}

TEST_CASE(log_is_safe_from_several_threads) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    Log log{folder.path()};
    std::vector<std::thread> threads{};
    for (int worker{0}; worker < 4; ++worker) {
        threads.emplace_back([&log]() {
            for (int index{0}; index < 50; ++index) {
                log.write(LogLevel::kInfo, "from a thread");
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    CHECK(log.failures() == 0U);
    CHECK(count_char(content_of(folder.path() + "/housewerk.log"), '\n') == 200U);
}
