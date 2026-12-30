// Scheduled cleans: unit and crontab text, and installing into the test's own folder with a fake systemctl and
// crontab (a runner that records what it was asked). Nothing here touches the real timers or crontab.

#include <sys/stat.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "core/store/atomic_file.hpp"
#include "features/schedule/schedule.hpp"
#include "features/schedule/schedule_job.hpp"
#include "platform/fs_delete.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace schedule = house::schedule;

namespace {

[[nodiscard]] bool exists(const std::string& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

/// A runner that records each command and answers like systemctl and crontab would.
struct FakePrograms final {
    std::vector<std::string> calls;
    std::string crontab;
    bool has_crontab{false};

    [[nodiscard]] schedule::Runner runner() {
        return [this](const std::vector<std::string>& arguments, const std::string& input, std::string& output) {
            std::string call{};
            for (const std::string& argument : arguments) {
                call += (call.empty() ? "" : " ") + argument;
            }
            calls.push_back(call);
            if (call == "/usr/bin/crontab -l") {
                output = has_crontab ? crontab : std::string{"no crontab for tester\n"};
                return has_crontab ? takt::Status::kOk : takt::Status::kSystemError;
            }
            if (call == "/usr/bin/crontab -") {
                crontab = input;
                has_crontab = true;
            }
            if (call.find(" show ") != std::string::npos) {
                output = "ActiveState=active\nNextElapseUSecRealtime=Sun 2026-12-13 03:30:00 +03\n";
            }
            return takt::Status::kOk;
        };
    }
};

[[nodiscard]] schedule::Setup systemd_setup(const std::string& folder, FakePrograms& programs) {
    schedule::Setup setup{};
    setup.via = schedule::Via::kSystemd;
    setup.unit_dir = folder + "/systemd/user";
    setup.systemctl = "/usr/bin/systemctl";
    setup.run = programs.runner();
    return setup;
}

[[nodiscard]] std::string base_of(const test::TempDirectory& folder) {
    const house::Expected<std::string> real{house::platform::real_path_of(folder.path())};
    CHECK(real.has_value());
    return real.has_value() ? real.value() : std::string{};
}

}  // namespace

TEST_CASE(schedule_reads_times_and_its_own_words) {
    std::uint32_t hour{0U};
    std::uint32_t minute{0U};
    CHECK(schedule::parse_time("03:30", hour, minute));
    CHECK((hour == 3U) && (minute == 30U));
    CHECK(schedule::parse_time("23:59", hour, minute));
    CHECK(!schedule::parse_time("24:00", hour, minute));
    CHECK(!schedule::parse_time("3:30", hour, minute));
    CHECK(!schedule::parse_time("03:60", hour, minute));
    CHECK(!schedule::parse_time("ab:cd", hour, minute));

    schedule::ScheduleSpec spec{};
    spec.frequency = schedule::Frequency::kWeekly;
    spec.hour = 22U;
    spec.minute = 5U;
    spec.developer = true;
    CHECK(schedule::spec_words(spec) == "weekly 22:05 developer");
    schedule::ScheduleSpec read{};
    REQUIRE(schedule::parse_spec_words(" weekly 22:05 developer", read));
    CHECK(read.frequency == schedule::Frequency::kWeekly);
    CHECK((read.hour == 22U) && (read.minute == 5U) && read.developer);
    CHECK(!schedule::parse_spec_words("hourly 22:05", read));
    CHECK(!schedule::parse_spec_words("daily 22:05 everything", read));
    CHECK(schedule::describe(spec) == "every Sunday at 22:05: the ticked safe and developer items");
}

TEST_CASE(schedule_writes_units_that_run_a_scheduled_clean) {
    schedule::ScheduleSpec spec{};
    const std::string service{schedule::service_unit(spec, "/usr/bin/housewerk")};
    CHECK(service.find("# housewerk-schedule: daily 03:30\n") == 0U);
    CHECK(service.find("ExecStart=/usr/bin/housewerk clean --scheduled --ticked --group=safe\n") != std::string::npos);
    CHECK(service.find("ConditionACPower=true") != std::string::npos);
    CHECK(service.find("IOSchedulingClass=idle") != std::string::npos);
    CHECK(service.find("TimeoutStartSec=2h") != std::string::npos);
    const std::string timer{schedule::timer_unit(spec)};
    CHECK(timer.find("OnCalendar=*-*-* 03:30:00\n") != std::string::npos);
    CHECK(timer.find("Persistent=true") != std::string::npos);
    spec.frequency = schedule::Frequency::kWeekly;
    spec.developer = true;
    CHECK(schedule::timer_unit(spec).find("OnCalendar=Sun *-*-* 03:30:00\n") != std::string::npos);
    CHECK(schedule::cron_line(spec, "/usr/bin/housewerk") ==
          "30 3 * * 0 /usr/bin/housewerk clean --scheduled --ticked --group=safe,developer >/dev/null 2>&1 "
          "# housewerk-schedule: weekly 03:30 developer");
}

TEST_CASE(schedule_replaces_only_its_own_crontab_line) {
    const std::string mine{"0 1 * * * /x clean # housewerk-schedule: daily 01:00"};
    const std::string crontab{"MAILTO=me\n15 2 * * * /usr/bin/backup\n" + mine + "\n"};
    CHECK(schedule::replace_cron_line(crontab, "new line") == "MAILTO=me\n15 2 * * * /usr/bin/backup\nnew line\n");
    CHECK(schedule::replace_cron_line(crontab, "") == "MAILTO=me\n15 2 * * * /usr/bin/backup\n");
    CHECK(schedule::replace_cron_line("", "only") == "only\n");
}

TEST_CASE(schedule_installs_shows_and_removes_a_user_timer) {
    const test::TempDirectory folder{};
    const std::string base{base_of(folder)};
    FakePrograms programs{};
    const schedule::Setup setup{systemd_setup(base, programs)};
    schedule::ScheduleSpec spec{};
    spec.developer = true;
    std::string message{};
    REQUIRE(schedule::install(setup, spec, "/usr/bin/housewerk", message) == takt::Status::kOk);
    CHECK(exists(setup.unit_dir + "/housewerk-clean.service"));
    CHECK(exists(setup.unit_dir + "/housewerk-clean.timer"));
    REQUIRE(programs.calls.size() == 2U);
    CHECK(programs.calls[0] == "/usr/bin/systemctl --user daemon-reload");
    CHECK(programs.calls[1] == "/usr/bin/systemctl --user enable --now housewerk-clean.timer");

    const schedule::ScheduleState state{schedule::read_state(setup)};
    CHECK(state.installed);
    CHECK(state.spec.developer);
    CHECK(state.detail == "timer active, next run Sun 2026-12-13 03:30:00 +03");

    programs.calls.clear();
    REQUIRE(schedule::remove(setup, message) == takt::Status::kOk);
    CHECK(!exists(setup.unit_dir + "/housewerk-clean.service"));
    CHECK(!exists(setup.unit_dir + "/housewerk-clean.timer"));
    REQUIRE(!programs.calls.empty());
    CHECK(programs.calls[0] == "/usr/bin/systemctl --user disable --now housewerk-clean.timer");
    CHECK(!schedule::read_state(setup).installed);
    // Removing again finds nothing to do.
    CHECK(schedule::remove(setup, message) == takt::Status::kOk);
}

TEST_CASE(schedule_leaves_a_unit_it_did_not_write) {
    const test::TempDirectory folder{};
    const std::string base{base_of(folder)};
    FakePrograms programs{};
    const schedule::Setup setup{systemd_setup(base, programs)};
    REQUIRE(house::core::ensure_folder(setup.unit_dir) == takt::Status::kOk);
    const std::string foreign{"[Unit]\nDescription=someone else's\n"};
    REQUIRE(house::core::write_file_atomically(setup.unit_dir + "/housewerk-clean.timer", foreign, 0644) ==
            takt::Status::kOk);
    std::string message{};
    CHECK(schedule::install(setup, schedule::ScheduleSpec{}, "/usr/bin/housewerk", message) ==
          takt::Status::kAlreadyExists);
    CHECK(schedule::remove(setup, message) == takt::Status::kAlreadyExists);
    CHECK(exists(setup.unit_dir + "/housewerk-clean.timer"));
    CHECK(programs.calls.size() == 1U);  // only the disable attempt; nothing written, nothing reloaded
}

TEST_CASE(schedule_refuses_programs_it_cannot_quote) {
    const test::TempDirectory folder{};
    FakePrograms programs{};
    const schedule::Setup setup{systemd_setup(base_of(folder), programs)};
    std::string message{};
    CHECK(schedule::install(setup, schedule::ScheduleSpec{}, "/opt/my apps/housewerk", message) ==
          takt::Status::kInvalidArgument);
    CHECK(schedule::install(setup, schedule::ScheduleSpec{}, "relative/housewerk", message) ==
          takt::Status::kInvalidArgument);
    CHECK(schedule::install(setup, schedule::ScheduleSpec{}, "/x/100%/housewerk", message) ==
          takt::Status::kInvalidArgument);
    CHECK(programs.calls.empty());
}

TEST_CASE(schedule_uses_the_crontab_without_systemd) {
    FakePrograms programs{};
    programs.has_crontab = true;
    programs.crontab = "15 2 * * * /usr/bin/backup\n";
    schedule::Setup setup{};
    setup.via = schedule::Via::kCron;
    setup.crontab = "/usr/bin/crontab";
    setup.run = programs.runner();
    std::string message{};
    REQUIRE(schedule::install(setup, schedule::ScheduleSpec{}, "/usr/bin/housewerk", message) == takt::Status::kOk);
    CHECK(programs.crontab.find("15 2 * * * /usr/bin/backup\n") == 0U);
    CHECK(programs.crontab.find("# housewerk-schedule: daily 03:30") != std::string::npos);
    const schedule::ScheduleState state{schedule::read_state(setup)};
    CHECK(state.installed);
    REQUIRE(schedule::remove(setup, message) == takt::Status::kOk);
    CHECK(programs.crontab == "15 2 * * * /usr/bin/backup\n");

    // No crontab yet: one is made with only Housewerk's line.
    FakePrograms empty{};
    setup.run = empty.runner();
    REQUIRE(schedule::install(setup, schedule::ScheduleSpec{}, "/usr/bin/housewerk", message) == takt::Status::kOk);
    CHECK(empty.crontab.find("30 3 * * * /usr/bin/housewerk") == 0U);
}

TEST_CASE(schedule_job_runs_its_actions_off_the_callers_thread) {
    const test::TempDirectory folder{};
    const std::string base{base_of(folder)};
    FakePrograms programs{};
    const std::string unit_dir{systemd_setup(base, programs).unit_dir};
    schedule::ScheduleJob job{[setup = systemd_setup(base, programs)]() { return setup; }, "/usr/bin/housewerk"};
    const auto wait{[&job]() {
        // At most 10 s: each action writes two small files and calls the fake programs.
        for (int round{0}; (round < 1000) && job.busy(); ++round) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        CHECK(!job.busy());
        return job.outcome();
    }};
    REQUIRE(job.refresh());
    schedule::JobOutcome outcome{wait()};
    CHECK(outcome.done);
    CHECK(!outcome.state.installed);
    CHECK(outcome.where == "a systemd user timer");
    schedule::ScheduleSpec spec{};
    spec.frequency = schedule::Frequency::kWeekly;
    REQUIRE(job.set(spec));
    outcome = wait();
    CHECK(outcome.ok);
    CHECK(outcome.state.installed);
    CHECK(outcome.state.spec.frequency == schedule::Frequency::kWeekly);
    REQUIRE(job.remove());
    outcome = wait();
    CHECK(outcome.ok);
    CHECK(!outcome.state.installed);
    CHECK(!exists(unit_dir + "/housewerk-clean.timer"));
}
