// Update check: versions, GitHub's answer (fixed bodies), the weekly-due rule, the job with a fake check, and the
// build without network code. Nothing here reaches the network.

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include "core/clock.hpp"
#include "core/store/atomic_file.hpp"
#include "core/store/settings.hpp"
#include "features/update/update.hpp"
#include "features/update/update_job.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace up = house::update;

namespace {

constexpr std::int64_t kDay{86400};
constexpr const char* kReleaseBody{
    R"({"url":"https://api.github.com/x","html_url":"https://github.com/Emre-Balci/housewerk/releases/tag/v0.2.0",
        "tag_name":"v0.2.0","draft":false,"prerelease":false,"assets":[{"name":"a","size":3}],"body":"notes \"q\""})"};

[[nodiscard]] up::Version version(const char* text) {
    const auto parsed{up::parse_version(text)};
    CHECK(parsed.has_value());
    return parsed.has_value() ? parsed.value() : up::Version{};
}

void wait_for(const up::UpdateJob& job, const std::uint64_t finished) {
    for (int index{0}; (index < 2000) && (job.finished() < finished); ++index) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
}

}  // namespace

TEST_CASE(update_parses_versions) {
    CHECK(version("1.2.3").major == 1U);
    CHECK(version("v10.20.30").minor == 20U);
    CHECK(version("v10.20.30").patch == 30U);
    CHECK(!version("1.2.3").prerelease);
    CHECK(version("1.2.3-rc1").prerelease);
    CHECK(!version("1.2.3+build5").prerelease);
    for (const char* bad : {"", "v", "1", "1.2", "1.2.", "1.2.x", "a.b.c", "1.2.3-", "1.2.3+", "-1.2.3", "1.2.3.4",
                            "1.2.3 ", "1234567890.0.0", "vv1.2.3", "1..3"}) {
        CHECK(!up::parse_version(bad).has_value());
    }
}

TEST_CASE(update_compares_versions) {
    CHECK(up::is_newer(version("0.2.0"), version("0.1.0")));
    CHECK(up::is_newer(version("0.1.1"), version("0.1.0")));
    CHECK(up::is_newer(version("1.0.0"), version("0.9.9")));
    CHECK(up::is_newer(version("0.10.0"), version("0.9.0")));
    CHECK(!up::is_newer(version("0.1.0"), version("0.1.0")));
    CHECK(!up::is_newer(version("0.1.0"), version("0.2.0")));
    CHECK(!up::is_newer(version("0.9.9"), version("1.0.0")));
    // A pre-release is never offered; a pre-release in use is older than its release.
    CHECK(!up::is_newer(version("2.0.0-rc1"), version("0.1.0")));
    CHECK(up::is_newer(version("0.1.0"), version("0.1.0-rc1")));
    CHECK(!up::is_newer(version("0.1.0"), version("0.1.1-rc1")));
}

TEST_CASE(update_parses_the_release) {
    const auto release{up::parse_release(kReleaseBody)};
    REQUIRE(release.has_value());
    CHECK(release.value().tag == "v0.2.0");
    CHECK(release.value().url == "https://github.com/Emre-Balci/housewerk/releases/tag/v0.2.0");
    CHECK(!up::parse_release("").has_value());
    CHECK(!up::parse_release("[]").has_value());
    CHECK(!up::parse_release(R"({"html_url":"https://x"})").has_value());
    CHECK(!up::parse_release(R"({"tag_name":3})").has_value());
    CHECK(!up::parse_release(R"({"tag_name":"v1.0.0"} junk)").has_value());
    CHECK(!up::parse_release(R"({"message":"Not Found")").has_value());
}

TEST_CASE(update_evaluates_answers) {
    const up::CheckResult newer{up::evaluate_answer(takt::Status::kOk, 200, kReleaseBody, "0.1.0")};
    CHECK(newer.outcome == up::Outcome::kNewer);
    CHECK(newer.latest == "0.2.0");
    CHECK(newer.current == "0.1.0");
    CHECK(newer.url == "https://github.com/Emre-Balci/housewerk/releases/tag/v0.2.0");
    CHECK(newer.message.find("0.2.0") != std::string::npos);

    const up::CheckResult same{up::evaluate_answer(takt::Status::kOk, 200, kReleaseBody, "0.2.0")};
    CHECK(same.outcome == up::Outcome::kUpToDate);
    const up::CheckResult ahead{up::evaluate_answer(takt::Status::kOk, 200, kReleaseBody, "0.3.0")};
    CHECK(ahead.outcome == up::Outcome::kUpToDate);

    // An address that is not plain https is not shown.
    const up::CheckResult odd{up::evaluate_answer(
        takt::Status::kOk, 200, R"json({"tag_name":"v0.2.0","html_url":"javascript:alert(1)"})json", "0.1.0")};
    CHECK(odd.outcome == up::Outcome::kNewer);
    CHECK(odd.url == std::string{up::kReleasesPage});
}

TEST_CASE(update_failures_are_honest) {
    for (const std::int32_t code : {404, 403, 429, 500, 301}) {
        const up::CheckResult result{
            up::evaluate_answer(takt::Status::kOk, code, R"({"message":"Not Found"})", "0.1.0")};
        CHECK(result.outcome == up::Outcome::kFailed);
        CHECK(result.status != takt::Status::kOk);
        CHECK(result.message.find("cannot say whether") != std::string::npos);
        CHECK(result.latest.empty());
    }
    CHECK(up::evaluate_answer(takt::Status::kOk, 404, "", "0.1.0").message.find("private") != std::string::npos);
    CHECK(up::evaluate_answer(takt::Status::kOk, 403, "", "0.1.0").message.find("rate limit") != std::string::npos);
    for (const takt::Status status : {takt::Status::kTimeout, takt::Status::kDisconnected, takt::Status::kResourceLimit,
                                      takt::Status::kSystemError}) {
        const up::CheckResult result{up::evaluate_answer(status, 0, "", "0.1.0")};
        CHECK(result.outcome == up::Outcome::kFailed);
        CHECK(result.status == status);
    }
    CHECK(up::evaluate_answer(takt::Status::kOk, 200, "<html>", "0.1.0").outcome == up::Outcome::kFailed);
    CHECK(up::evaluate_answer(takt::Status::kOk, 200, R"({"tag_name":"nightly"})", "0.1.0").outcome ==
          up::Outcome::kFailed);
    CHECK(up::evaluate_answer(takt::Status::kOk, 200, kReleaseBody, "garbage").outcome == up::Outcome::kFailed);
}

TEST_CASE(update_weekly_check_is_due) {
    const std::int64_t now{1800000000};
    CHECK(!up::check_is_due(false, false, 0, now));
    CHECK(up::check_is_due(true, false, 0, now));
    CHECK(!up::check_is_due(true, true, 0, now));
    CHECK(!up::check_is_due(true, false, now - (6 * kDay), now));
    CHECK(up::check_is_due(true, false, now - (7 * kDay), now));
    CHECK(up::check_is_due(true, false, now - (30 * kDay), now));
    CHECK(!up::check_is_due(true, false, now - 1, now));
    // A clock that went back is not trusted to keep a check away for ever.
    CHECK(up::check_is_due(true, false, now + kDay, now));
}

TEST_CASE(update_user_agent_names_only_the_version) {
    CHECK(up::user_agent("0.1.0") == "housewerk/0.1.0");
}

TEST_CASE(update_job_checks_only_when_on_and_due) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    std::string file{folder.path() + "/housewerk/settings.json"};
    const house::core::ScopedFixedWallClock clock{1800000000};
    std::atomic<int> calls{0};
    const auto fake = [&calls]() {
        ++calls;
        up::CheckResult result{};
        result.outcome = up::Outcome::kNewer;
        result.latest = "9.9.9";
        result.message = "newer";
        return result;
    };

    up::UpdateJob job{[&file]() { return file; }, fake, false};
    // Off by default: loading checks nothing and writes nothing.
    REQUIRE(job.load());
    wait_for(job, 1U);
    CHECK(job.outcome().done);
    CHECK(!job.outcome().enabled);
    CHECK(calls.load() == 0);
    CHECK(!house::core::load_settings(file).value().update_check);

    // Turning it on checks at once (never checked) and remembers the time.
    REQUIRE(job.set_enabled(true));
    wait_for(job, 2U);
    CHECK(job.outcome().enabled);
    CHECK(job.outcome().checked);
    CHECK(up::has_notice(job.outcome()));
    CHECK(calls.load() == 1);
    CHECK(house::core::load_settings(file).value().update_check);
    CHECK(house::core::load_settings(file).value().last_update_check == 1800000000);

    // Loading again within the week does not check.
    REQUIRE(job.load());
    wait_for(job, 3U);
    CHECK(job.outcome().enabled);
    CHECK(!job.outcome().checked);
    CHECK(calls.load() == 1);

    // A week later it does.
    const house::core::ScopedFixedWallClock later{1800000000 + (7 * kDay)};
    REQUIRE(job.load());
    wait_for(job, 4U);
    CHECK(job.outcome().checked);
    CHECK(calls.load() == 2);

    // Turned off again: no check, and the setting is stored.
    REQUIRE(job.set_enabled(false));
    wait_for(job, 5U);
    CHECK(!job.outcome().enabled);
    CHECK(calls.load() == 2);
    CHECK(!house::core::load_settings(file).value().update_check);
}

TEST_CASE(update_job_never_checks_as_root) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    std::string file{folder.path() + "/settings.json"};
    const house::core::ScopedFixedWallClock clock{1800000000};
    std::atomic<int> calls{0};
    up::UpdateJob job{[&file]() { return file; },
                      [&calls]() {
                          ++calls;
                          return up::CheckResult{};
                      },
                      true};
    REQUIRE(job.set_enabled(true));
    wait_for(job, 1U);
    CHECK(job.outcome().enabled);
    CHECK(!job.outcome().checked);
    CHECK(calls.load() == 0);
}

TEST_CASE(update_job_leaves_a_newer_settings_file_alone) {
    const test::TempDirectory folder{};
    REQUIRE(folder.valid());
    std::string file{folder.path() + "/settings.json"};
    REQUIRE(house::core::write_file_atomically(file, R"({"schema": 9, "theme": "x"})", 0600) == takt::Status::kOk);
    std::atomic<int> calls{0};
    up::UpdateJob job{[&file]() { return file; },
                      [&calls]() {
                          ++calls;
                          return up::CheckResult{};
                      },
                      false};
    REQUIRE(job.set_enabled(true));
    wait_for(job, 1U);
    CHECK(!job.outcome().ok);
    CHECK(calls.load() == 0);
}

TEST_CASE(update_without_network_code_says_the_package_manager_updates) {
    if (!up::network_built()) {
        const up::CheckResult result{up::check_online("0.1.0")};
        CHECK(result.outcome == up::Outcome::kNotBuilt);
        CHECK(result.message == std::string{up::not_built_message()});
        CHECK(result.message.find("package manager") != std::string::npos);
    }
}
