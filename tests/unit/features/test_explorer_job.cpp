// The explorer's worker over a folder the test makes in its own temporary folder. It only reads, except that the
// exclusion test appends to a file in that folder too.

#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>

#include "core/engine/session.hpp"
#include "core/store/atomic_file.hpp"
#include "features/explorer/explorer_job.hpp"
#include "platform/environment.hpp"
#include "platform/fs_delete.hpp"
#include "takt/time/clock.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace explorer = house::explorer;

namespace {

[[nodiscard]] bool make_file(const std::string& path, const std::size_t size) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    for (std::size_t index{0U}; ok && (index < size); ++index) {
        ok = std::fputc('x', stream) != EOF;
    }
    return (stream != nullptr) && (std::fclose(stream) == 0) && ok;
}

/// The opener of a catalog that is not there.
[[nodiscard]] std::unique_ptr<house::core::Session> no_session(std::string& error) {
    error = "no catalog in this test";
    return nullptr;
}

/// Waits (at most 20 s) until @p job's exploration has finished and takes it.
[[nodiscard]] bool wait_finished(explorer::ExploreJob& job, explorer::FinishedExploration& finished) {
    const takt::TimePoint deadline{takt::MonotonicClock::now() + std::chrono::seconds{20}};
    bool taken{false};
    while (!taken && (takt::MonotonicClock::now() < deadline)) {
        taken = job.take_finished(finished);
        if (!taken) {
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
        }
    }
    return taken;
}

}  // namespace

TEST_CASE(job_explores_a_folder_and_hands_the_result_over_once) {
    const test::TempDirectory folder{};
    const house::Expected<std::string> real{house::platform::real_path_of(folder.path())};
    REQUIRE(real.has_value());
    const std::string& base{real.value()};
    CHECK(::mkdir((base + "/sub").c_str(), 0700) == 0);
    CHECK(make_file(base + "/sub/data", 16384U));
    CHECK(make_file(base + "/top", 4096U));

    explorer::ExploreJob job{no_session};
    CHECK(!job.running());
    REQUIRE(job.start(base));
    explorer::FinishedExploration finished{};
    REQUIRE(wait_finished(job, finished));
    CHECK(takt::is_ok(finished.status));
    CHECK(finished.path == base);
    REQUIRE(finished.result != nullptr);
    CHECK(finished.result->root.files == 2U);
    CHECK(finished.result->root.folders == 1U);
    CHECK(!finished.result->cancelled);
    CHECK(!job.take_finished(finished));
    CHECK(!job.running());
    CHECK(job.current_folder().empty());

    // A second exploration after the first one finished.
    REQUIRE(job.start(base + "/sub"));
    REQUIRE(wait_finished(job, finished));
    REQUIRE(finished.result != nullptr);
    CHECK(finished.result->root.files == 1U);
}

TEST_CASE(job_reports_a_path_that_is_no_folder) {
    const test::TempDirectory folder{};
    const house::Expected<std::string> real{house::platform::real_path_of(folder.path())};
    REQUIRE(real.has_value());
    explorer::ExploreJob job{no_session};
    REQUIRE(job.start(real.value() + "/missing"));
    explorer::FinishedExploration finished{};
    REQUIRE(wait_finished(job, finished));
    CHECK(!takt::is_ok(finished.status));
    CHECK(finished.result == nullptr);
}

TEST_CASE(job_can_be_cancelled_and_destroyed_while_running) {
    const test::TempDirectory folder{};
    const house::Expected<std::string> real{house::platform::real_path_of(folder.path())};
    REQUIRE(real.has_value());
    const std::string& base{real.value()};
    // Enough folders for the walk not to be over before the cancel is seen, whatever happens first.
    for (int index{0}; index < 40; ++index) {
        CHECK(::mkdir((base + "/d" + std::to_string(index)).c_str(), 0700) == 0);
    }
    explorer::ExploreJob job{no_session};
    REQUIRE(job.start(base));
    // One at a time: refused while the walk runs, allowed again once it is over, which on a fast moment it already is
    // (requiring the refusal failed 3 runs in 12 on a loaded machine). Either way the cancel below ends what runs.
    static_cast<void>(job.start(base));
    job.cancel();
    explorer::FinishedExploration finished{};
    REQUIRE(wait_finished(job, finished));
    // Stopped at once, the walk may not have begun (kInterrupted, no result); otherwise the result says cancelled.
    if (takt::is_ok(finished.status)) {
        REQUIRE(finished.result != nullptr);
    } else {
        CHECK(finished.status == takt::Status::kInterrupted);
        CHECK(finished.result == nullptr);
    }

    // Destroyed while a walk may still run: the destructor cancels and joins.
    explorer::ExploreJob other{no_session};
    REQUIRE(other.start(base));
}

TEST_CASE(job_says_when_the_catalog_cannot_be_opened) {
    explorer::ExploreJob job{no_session};
    job.request_matches("/tmp");
    explorer::PathMatches matches{};
    const takt::TimePoint deadline{takt::MonotonicClock::now() + std::chrono::seconds{20}};
    bool taken{false};
    while (!taken && (takt::MonotonicClock::now() < deadline)) {
        taken = job.take_matches(matches);
        if (!taken) {
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
        }
    }
    REQUIRE(taken);
    CHECK(matches.path == "/tmp");
    CHECK(matches.matches.empty());
    CHECK(matches.error == "no catalog in this test");
}

TEST_CASE(append_exclusion_adds_a_line_once_and_refuses_what_the_file_cannot_hold) {
    const test::TempDirectory folder{};
    const house::Expected<std::string> real{house::platform::real_path_of(folder.path())};
    REQUIRE(real.has_value());
    const std::string file{real.value() + "/config/exclusions.txt"};
    const house::Expected<house::platform::UserEnvironment> environment{
        house::platform::make_user_environment("tester", real.value(), house::platform::Variables{}, "")};
    REQUIRE(environment.has_value());

    std::string message{};
    CHECK(takt::is_ok(explorer::append_exclusion(file, environment.value(), "/data/keep", message)));
    CHECK(message.find("Excluded /data/keep") == 0U);
    CHECK(takt::is_ok(explorer::append_exclusion(file, environment.value(), "/data/more", message)));
    CHECK(takt::is_ok(explorer::append_exclusion(file, environment.value(), "/data/keep", message)));
    CHECK(message.find("excluded already") != std::string::npos);
    const house::Expected<std::string> text{house::core::read_small_file(file, 4096U)};
    REQUIRE(text.has_value());
    CHECK(text.value() == "/data/keep\n/data/more\n");

    CHECK(explorer::append_exclusion(file, environment.value(), "relative", message) == takt::Status::kInvalidArgument);
    CHECK(explorer::append_exclusion(file, environment.value(), "/a\nb", message) == takt::Status::kInvalidArgument);
    CHECK(explorer::append_exclusion(file, environment.value(), "/a/$HOME", message) == takt::Status::kInvalidArgument);
    const house::Expected<std::string> unchanged{house::core::read_small_file(file, 4096U)};
    REQUIRE(unchanged.has_value());
    CHECK(unchanged.value() == text.value());
}
