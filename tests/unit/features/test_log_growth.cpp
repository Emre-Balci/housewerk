// log-growth: rotated copies' names, the journal's file names, rates and samples, the journald and logrotate
// settings, the advice, and a whole check over a fixture /var/log in the test's own temporary folder. It only reads,
// apart from the samples file, which is in that folder too.

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include "core/store/atomic_file.hpp"
#include "features/log_growth/log_growth.hpp"
#include "features/log_growth/log_growth_format.hpp"
#include "features/log_growth/log_limits.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace lg = house::loggrowth;

namespace {

constexpr std::int64_t kNow{1800000000};
constexpr std::int64_t kDay{86400};
constexpr std::uint64_t kMiB{std::uint64_t{1U} << 20U};
constexpr const char* kMachine{"0123456789abcdef0123456789abcdef"};

[[nodiscard]] bool write_file(const std::string& path, const std::string& content, const std::int64_t mtime) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    if (stream == nullptr) {
        return false;
    }
    const std::size_t written{std::fwrite(content.data(), 1U, content.size(), stream)};
    if ((std::fclose(stream) != 0) || (written != content.size())) {
        return false;
    }
    const std::array<struct timespec, 2U> times{
        {{static_cast<std::time_t>(mtime), 0}, {static_cast<std::time_t>(mtime), 0}}};
    return ::utimensat(AT_FDCWD, path.c_str(), times.data(), 0) == 0;
}

[[nodiscard]] bool make_folders(const std::string& base, const std::vector<std::string>& folders) {
    bool made{true};
    for (const std::string& folder : folders) {
        made = made && (::mkdir((base + folder).c_str(), 0755) == 0);
    }
    return made;
}

[[nodiscard]] const lg::Log* find(const std::vector<lg::Log>& logs, const std::string& path) {
    for (const lg::Log& log : logs) {
        if (log.path == path) {
            return &log;
        }
    }
    return nullptr;
}

[[nodiscard]] lg::Log file_log(const std::string& path, const std::uint64_t bytes, const std::uint64_t per_day) {
    lg::Log log{};
    log.path = path;
    log.current = true;
    log.bytes = bytes;
    log.per_day = per_day;
    log.source = (per_day > 0U) ? lg::Source::kRotation : lg::Source::kNone;
    return log;
}

}  // namespace

TEST_CASE(log_growth_rotated_names_give_their_log) {
    CHECK(lg::rotated_base("syslog.1") == "syslog");
    CHECK(lg::rotated_base("syslog.2.gz") == "syslog");
    CHECK(lg::rotated_base("dpkg.log-20261201") == "dpkg.log");
    CHECK(lg::rotated_base("dpkg.log-2026120113.xz") == "dpkg.log");
    CHECK(lg::rotated_base("messages-2026-12-01") == "messages");
    CHECK(lg::rotated_base("Xorg.0.log.old") == "Xorg.0.log");
    CHECK(lg::rotated_base("eipp.log.xz") == "eipp.log");
    CHECK(lg::rotated_base("history.log.10.zst") == "history.log");
    // Current files.
    CHECK(lg::rotated_base("syslog").empty());
    CHECK(lg::rotated_base("Xorg.0.log").empty());
    CHECK(lg::rotated_base("boot.log").empty());
    CHECK(lg::rotated_base("app-2026.log").empty());
    CHECK(lg::rotated_base(".1").empty());
}

TEST_CASE(log_growth_journal_names_hold_their_first_entry) {
    // 0x00060a24181e4000 microseconds is 1700000000 seconds.
    const std::string archived{std::string{"system@"} + kMachine + "-00000000000000a1-00060a24181e4000.journal"};
    CHECK(lg::journal_head_time(archived) == 1700000000);
    CHECK(lg::journal_head_time("user-1000@" + std::string{kMachine} + "-0000000000000001-00060a24181e4000.journal") ==
          1700000000);
    CHECK(lg::journal_head_time("system.journal") == 0);
    CHECK(lg::journal_head_time("user-1000.journal") == 0);
    CHECK(lg::journal_head_time("system@00060a24181e4000-1234567890abcdef.journal~") == 0);
    CHECK(lg::journal_head_time("system@" + std::string{kMachine} + "-01-00060a24181e4000.journal") == 1700000000);
    CHECK(lg::journal_head_time("system@" + std::string{kMachine} + "-01-60a24181e4000.journal") == 0);
    CHECK(lg::journal_head_time("system@nothex-01-00060a24181e4000.journal") == 0);
}

TEST_CASE(log_growth_rates_per_day) {
    CHECK(lg::per_day(1000U, kDay) == 1000U);
    CHECK(lg::per_day(1000U, kDay / 2) == 2000U);
    CHECK(lg::per_day(7U * kMiB, 7 * kDay) == kMiB);
    CHECK(lg::per_day(1000U, 0) == 0U);
    CHECK(lg::per_day(1000U, -5) == 0U);
    CHECK(lg::per_day(UINT64_MAX, 1) == UINT64_MAX);
}

TEST_CASE(log_growth_samples_round_trip_and_skip_bad_lines) {
    const std::string text{
        "# housewerk log sizes 1\n/var/log/syslog\t100\t4096\t7\n/var/log/syslog\t50\t2048\t7\n"
        "not a path\t1\t2\t3\n/var/log/a\tx\t1\t1\n/var/log/b\t1\t2\n/var/log/c\t1\t2\t3\t4\n"};
    const lg::Samples samples{lg::parse_samples(text)};
    REQUIRE(samples.size() == 1U);
    const std::vector<lg::Sample>& syslog{samples.begin()->second};
    REQUIRE(syslog.size() == 2U);
    CHECK(syslog[0].time == 50);  // sorted by time
    CHECK(syslog[1].bytes == 4096U);
    CHECK(lg::format_samples(lg::parse_samples(lg::format_samples(samples))) == lg::format_samples(samples));
    CHECK(lg::parse_samples("/var/log/syslog\t1\t2\t3\n").empty());  // no header
    CHECK(lg::parse_samples("").empty());
}

TEST_CASE(log_growth_samples_are_spaced_aged_and_dropped) {
    std::vector<lg::Log> logs{file_log("/var/log/syslog", 1000U, 0U)};
    logs[0].inode = 9U;
    lg::Log journal{file_log("/var/log/journal/x", 5000U, 0U)};
    journal.journal = true;
    logs.push_back(journal);
    lg::Samples samples{};
    samples["/var/log/gone"].push_back(lg::Sample{kNow - 10, 1U, 1U});
    samples["/var/log/syslog"].push_back(lg::Sample{kNow - (100 * kDay), 1U, 9U});  // too old
    lg::add_samples(samples, logs, kNow);
    REQUIRE(samples.size() == 1U);  // the journal is not sampled, a gone log is dropped
    REQUIRE(samples["/var/log/syslog"].size() == 1U);
    // Two runs close together: the second is kept, a third within the hour replaces it.
    lg::add_samples(samples, logs, kNow + 60);
    CHECK(samples["/var/log/syslog"].size() == 2U);
    logs[0].bytes = 2000U;
    lg::add_samples(samples, logs, kNow + 120);
    REQUIRE(samples["/var/log/syslog"].size() == 2U);
    CHECK(samples["/var/log/syslog"][1].time == kNow + 120);
    CHECK(samples["/var/log/syslog"][1].bytes == 2000U);
    // The newest sample moves until it is an hour from the one before; then the next run adds one.
    lg::add_samples(samples, logs, kNow + 7200);
    REQUIRE(samples["/var/log/syslog"].size() == 2U);
    CHECK(samples["/var/log/syslog"][1].time == kNow + 7200);
    lg::add_samples(samples, logs, kNow + 7260);
    CHECK(samples["/var/log/syslog"].size() == 3U);
    // At most kMaxSamplesPerLog, the newest.
    for (std::int64_t hour{3}; hour < 50; ++hour) {
        lg::add_samples(samples, logs, kNow + (hour * 3600));
    }
    CHECK(samples["/var/log/syslog"].size() == lg::kMaxSamplesPerLog);
    CHECK(samples["/var/log/syslog"].back().time == kNow + (std::int64_t{49} * 3600));
}

TEST_CASE(log_growth_measured_growth_counts_rotations) {
    const std::vector<lg::Sample> samples{
        {0, 100U, 1U}, {3600, 300U, 1U}, {7200, 50U, 2U}, {10800, 80U, 2U}, {14400, 10U, 2U}};
    const lg::Measured measured{lg::measure(samples)};
    CHECK(measured.grown == 200U + 50U + 30U + 10U);
    CHECK(measured.span == 14400);
    CHECK(lg::measure({}).span == 0);
    CHECK(lg::measure({{0, 5U, 1U}}).grown == 0U);
}

TEST_CASE(log_growth_rates_come_from_the_best_source) {
    lg::Log log{file_log("/var/log/syslog", 10U * kMiB, 0U)};
    log.newest_rotation = kNow - (2 * kDay);
    log.birth = kNow - (10 * kDay);
    lg::decide_rate(log, nullptr, kNow);
    CHECK(log.source == lg::Source::kRotation);
    CHECK(log.per_day == 5U * kMiB);
    CHECK(log.span == 2 * kDay);
    // A birth after the last rotation (create mode) is the later start.
    log.birth = kNow - kDay;
    lg::decide_rate(log, nullptr, kNow);
    CHECK(log.source == lg::Source::kBirth);
    CHECK(log.per_day == 10U * kMiB);
    // Too recent to say.
    log.birth = kNow - 60;
    log.newest_rotation = 0;
    lg::decide_rate(log, nullptr, kNow);
    CHECK(log.source == lg::Source::kNone);
    CHECK(log.per_day == 0U);
    // Samples over an hour help only when nothing else does; over a day they win.
    const std::vector<lg::Sample> hour{{kNow - 3600, 0U, 1U}, {kNow, kMiB, 1U}};
    lg::decide_rate(log, &hour, kNow);
    CHECK(log.source == lg::Source::kSamples);
    CHECK(log.per_day == 24U * kMiB);
    log.birth = kNow - (5 * kDay);
    lg::decide_rate(log, &hour, kNow);
    CHECK(log.source == lg::Source::kBirth);
    const std::vector<lg::Sample> days{{kNow - (2 * kDay), 0U, 1U}, {kNow, 4U * kMiB, 1U}};
    lg::decide_rate(log, &days, kNow);
    CHECK(log.source == lg::Source::kSamples);
    CHECK(log.per_day == 2U * kMiB);
    // The journal: its entries' span; samples are not used.
    lg::Log journal{file_log("/var/log/journal/x", 30U * kMiB, 0U)};
    journal.journal = true;
    journal.oldest_entry = kNow - (3 * kDay);
    lg::decide_rate(journal, &days, kNow);
    CHECK(journal.source == lg::Source::kJournal);
    CHECK(journal.per_day == 10U * kMiB);
    // Only rotated copies: no rate.
    lg::Log rotated{};
    rotated.path = "/var/log/old.log";
    rotated.newest_rotation = kNow - kDay;
    lg::decide_rate(rotated, nullptr, kNow);
    CHECK(rotated.source == lg::Source::kNone);
}

TEST_CASE(log_growth_sizes_and_time_spans) {
    std::uint64_t bytes{0U};
    CHECK(lg::parse_size("512M", bytes) && (bytes == 512U * kMiB));
    CHECK(lg::parse_size("4G", bytes) && (bytes == 4096U * kMiB));
    CHECK(lg::parse_size("100k", bytes) && (bytes == 102400U));
    CHECK(lg::parse_size("1048576", bytes) && (bytes == kMiB));
    CHECK(lg::parse_size(" 2 GB ", bytes) && (bytes == 2048U * kMiB));
    CHECK(!lg::parse_size("", bytes));
    CHECK(!lg::parse_size("M", bytes));
    CHECK(!lg::parse_size("5X", bytes));
    CHECK(!lg::parse_size("5%", bytes));
    CHECK(!lg::parse_size("99999999999999999999", bytes));
    CHECK(!lg::parse_size("99999999999T", bytes));
    std::int64_t seconds{0};
    CHECK(lg::parse_timespan("3600", seconds) && (seconds == 3600));
    CHECK(lg::parse_timespan("5d", seconds) && (seconds == 5 * kDay));
    CHECK(lg::parse_timespan("2 weeks", seconds) && (seconds == 14 * kDay));
    CHECK(lg::parse_timespan("1month", seconds) && (seconds == 2629800));
    CHECK(lg::parse_timespan("1d 12h", seconds) && (seconds == kDay + (std::int64_t{12} * 3600)));
    CHECK(lg::parse_timespan("1y", seconds) && (seconds == 31557600));
    CHECK(lg::parse_timespan("10min", seconds) && (seconds == 600));
    CHECK(!lg::parse_timespan("", seconds));
    CHECK(!lg::parse_timespan("soon", seconds));
    CHECK(!lg::parse_timespan("5 fortnights", seconds));
}

TEST_CASE(log_growth_journald_settings) {
    lg::JournaldLimits limits{};
    lg::apply_journald(
        "[Journal]\n#SystemMaxUse=1G\nSystemMaxUse = 2G\nMaxRetentionSec=1month\n[Other]\n"
        "SystemMaxUse=8G\n",
        "/etc/systemd/journald.conf", limits);
    CHECK(limits.max_use_set);
    CHECK(limits.max_use == 2048U * kMiB);
    CHECK(limits.max_use_file == "/etc/systemd/journald.conf");
    CHECK(limits.max_retention == 2629800);
    lg::apply_journald("[Journal]\nSystemMaxUse=\nStorage=volatile\n", "drop-in", limits);
    CHECK(!limits.max_use_set);
    CHECK(limits.storage == "volatile");
    // journald's default: 10% of the file system, at most 4 GiB.
    const lg::JournalLimit small{lg::journal_limit(lg::JournaldLimits{}, kMiB * 10U * 1024U)};
    CHECK(small.by_default);
    CHECK(small.bytes == 1024U * kMiB);
    CHECK(lg::journal_limit(lg::JournaldLimits{}, kMiB * 1000U * 1024U).bytes == lg::kJournalDefaultCap);
}

TEST_CASE(log_growth_journald_drop_ins_in_order) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(make_folders(base, {"/etc", "/etc/systemd", "/etc/systemd/journald.conf.d", "/run", "/run/systemd",
                                "/run/systemd/journald.conf.d", "/usr", "/usr/lib", "/usr/lib/systemd",
                                "/usr/lib/systemd/journald.conf.d"}));
    REQUIRE(write_file(base + "/etc/systemd/journald.conf", "[Journal]\nSystemMaxUse=1G\n", kNow));
    // /usr/lib's 10-size.conf is hidden by /etc's; 20-later.conf from /run applies last.
    REQUIRE(write_file(base + "/usr/lib/systemd/journald.conf.d/10-size.conf", "[Journal]\nSystemMaxUse=9G\n", kNow));
    REQUIRE(write_file(base + "/etc/systemd/journald.conf.d/10-size.conf", "[Journal]\nSystemMaxUse=3G\n", kNow));
    REQUIRE(write_file(base + "/run/systemd/journald.conf.d/20-later.conf", "[Journal]\nMaxRetentionSec=2d\n", kNow));
    REQUIRE(write_file(base + "/etc/systemd/journald.conf.d/notes.txt", "[Journal]\nSystemMaxUse=7G\n", kNow));
    house::platform::SystemRoots roots{};
    roots.prefix = base;
    const lg::JournaldLimits limits{lg::read_journald(roots)};
    CHECK(limits.max_use_set);
    CHECK(limits.max_use == 3072U * kMiB);
    CHECK(limits.max_use_file == "/etc/systemd/journald.conf.d/10-size.conf");
    CHECK(limits.max_retention == 2 * kDay);
}

TEST_CASE(log_growth_logrotate_rules) {
    lg::RotateRule defaults{};
    std::vector<lg::RotateRule> rules{};
    std::vector<std::string> includes{};
    const std::string text{
        "# global\nweekly\nrotate 4\ncompress\ninclude /etc/logrotate.d\n"
        "/var/log/wtmp {\n    monthly\n    rotate 1\n}\n"
        "\"/var/log/nginx/*.log\" /var/log/other.log\n{\n    daily\n    size=100M\n"
        "    postrotate\n        kill -HUP 1 { }\n        maxsize 1G\n    endscript\n"
        "    nocompress\n}\n"};
    lg::parse_logrotate(text, "/etc/logrotate.conf", defaults, rules, includes);
    REQUIRE(rules.size() == 2U);
    REQUIRE(includes.size() == 1U);
    CHECK(includes[0] == "/etc/logrotate.d");
    CHECK(defaults.frequency == "weekly");
    CHECK(defaults.rotate == 4U);
    CHECK(rules[0].patterns == (std::vector<std::string>{"/var/log/wtmp"}));
    CHECK(rules[0].frequency == "monthly");
    CHECK(rules[0].rotate == 1U);
    CHECK(rules[0].compress);
    CHECK(rules[1].patterns == (std::vector<std::string>{"/var/log/nginx/*.log", "/var/log/other.log"}));
    CHECK(rules[1].frequency == "daily");
    CHECK(rules[1].size == 100U * kMiB);
    CHECK(rules[1].maxsize == 0U);  // inside the script: not a directive
    CHECK(!rules[1].compress);
    CHECK(rules[1].file == "/etc/logrotate.conf");
    lg::RotateConfig config{};
    config.installed = true;
    config.rules = rules;
    CHECK(lg::rule_for(config, "/var/log/nginx/access.log") == &config.rules[1]);
    CHECK(lg::rule_for(config, "/var/log/nginx/sub/access.log") == nullptr);
    CHECK(lg::rule_for(config, "/var/log/wtmp") == config.rules.data());
    CHECK(lg::rule_for(config, "/var/log/syslog") == nullptr);
    CHECK(lg::period_days(rules[0]) == 30U);
    CHECK(lg::period_days(rules[1]) == 1U);
    CHECK(lg::period_days(lg::RotateRule{}) == 7U);
}

TEST_CASE(log_growth_logrotate_includes_skip_backups) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(make_folders(base, {"/etc", "/etc/logrotate.d"}));
    REQUIRE(write_file(base + "/etc/logrotate.conf", "daily\ninclude /etc/logrotate.d\n", kNow));
    REQUIRE(write_file(base + "/etc/logrotate.d/b-app", "/var/log/b.log {\n  rotate 2\n}\n", kNow));
    REQUIRE(write_file(base + "/etc/logrotate.d/a-app", "/var/log/a.log {\n  weekly\n}\n", kNow));
    REQUIRE(write_file(base + "/etc/logrotate.d/a-app.dpkg-old", "/var/log/old.log {\n}\n", kNow));
    REQUIRE(write_file(base + "/etc/logrotate.d/c-app~", "/var/log/c.log {\n}\n", kNow));
    house::platform::SystemRoots roots{};
    roots.prefix = base;
    const lg::RotateConfig config{lg::read_logrotate(roots)};
    CHECK(config.installed);
    REQUIRE(config.rules.size() == 2U);
    CHECK(config.rules[0].file == "/etc/logrotate.d/a-app");
    CHECK(config.rules[0].frequency == "weekly");
    CHECK(config.rules[1].frequency == "daily");  // the defaults of logrotate.conf
    CHECK(config.rules[1].rotate == 2U);
    roots.prefix = base + "/nothing";
    CHECK(!lg::read_logrotate(roots).installed);
}

TEST_CASE(log_growth_suggested_sizes) {
    CHECK(lg::suggested_journal_size(0U, 0U) == 256U * kMiB);
    CHECK(lg::suggested_journal_size(10U * kMiB, 0U) == 512U * kMiB);  // 300 MiB, rounded up
    CHECK(lg::suggested_journal_size(1024U * kMiB, 4096U * kMiB) == 4096U * kMiB);
    CHECK(lg::suggested_journal_size(UINT64_MAX, 0U) == UINT64_MAX);
    CHECK(lg::suggested_maxsize(0U) == 64U * kMiB);
    CHECK(lg::suggested_maxsize(100U * kMiB) == 128U * kMiB);
    CHECK(lg::suggested_maxsize(5000U * kMiB) == 1024U * kMiB);
}

TEST_CASE(log_growth_advice) {
    lg::RotateConfig rotate{};
    rotate.installed = true;
    lg::RotateRule weekly{};
    weekly.patterns.emplace_back("/var/log/app.log");
    weekly.file = "/etc/logrotate.d/app";
    rotate.rules.push_back(weekly);
    lg::RotateRule sized{weekly};
    sized.patterns = {"/var/log/sized.log"};
    sized.maxsize = 100U * kMiB;
    rotate.rules.push_back(sized);
    lg::Log journal{file_log("/var/log/journal/" + std::string{kMachine}, 100U * kMiB, 2U * kMiB)};
    journal.journal = true;
    const std::vector<lg::Log> logs{
        journal,
        file_log("/var/log/app.log", kMiB, 100U * kMiB),         // weekly: 700 MiB before rotation
        file_log("/var/log/sized.log", kMiB, 100U * kMiB),       // has a maxsize
        file_log("/var/log/big unrotated.log", 80U * kMiB, 0U),  // no rule, large
        file_log("/var/log/small.log", kMiB, kMiB),              // no rule, small and slow
        file_log("/var/log/lastlog", 300U * kMiB, 0U),           // records, not a text log
    };
    const std::vector<lg::Advice> advice{lg::advise(logs, lg::JournaldLimits{}, rotate, kMiB * 1000U * 1024U)};
    REQUIRE(advice.size() == 3U);
    // The default 4 GiB keeps 2048 days of a 2 MiB-a-day journal: 256 MiB keeps 30.
    CHECK(advice[0].file == "/etc/systemd/journald.conf.d/size.conf");
    CHECK(advice[0].lines == "[Journal]\nSystemMaxUse=256M");
    CHECK(advice[1].log == "/var/log/app.log");
    CHECK(advice[1].file == "/etc/logrotate.d/app");
    CHECK(advice[1].lines == "maxsize 128M");
    CHECK(advice[2].file == "/etc/logrotate.d/big_unrotated.log");
    CHECK(advice[2].lines.find("\"/var/log/big unrotated.log\" {\n") == 0U);
    CHECK(advice[2].lines.find("maxsize 64M") != std::string::npos);
    // A journal limit that keeps less than a week: find what logs most.
    lg::JournaldLimits tight{};
    tight.max_use_set = true;
    tight.max_use = 10U * kMiB;
    const std::vector<lg::Advice> short_journal{lg::advise({journal}, tight, rotate, 0U)};
    REQUIRE(short_journal.size() == 1U);
    CHECK(short_journal[0].file.empty());
    CHECK(short_journal[0].lines.find("journalctl") == 0U);
    // A volatile journal, and a journal in /run, get none; nor does a machine without logrotate for small logs.
    tight.storage = "volatile";
    CHECK(lg::advise({journal}, tight, rotate, 0U).empty());
    lg::Log runtime{journal};
    runtime.path = "/run/log/journal/" + std::string{kMachine};
    CHECK(lg::advise({runtime}, lg::JournaldLimits{}, rotate, kMiB * 1000U * 1024U).empty());
    const std::vector<lg::Advice> none{
        lg::advise({file_log("/var/log/big.log", 80U * kMiB, 0U)}, lg::JournaldLimits{}, lg::RotateConfig{}, 0U)};
    REQUIRE(none.size() == 1U);
    CHECK(none[0].file.empty());
    CHECK(none[0].lines.empty());
}

TEST_CASE(log_growth_finds_logs_their_copies_and_the_journal) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    const std::string journal{std::string{"/var/log/journal/"} + kMachine};
    REQUIRE(make_folders(base, {"/var", "/var/log", "/var/log/apt", "/var/log/journal", journal}));
    const std::string content(5000U, 'x');
    REQUIRE(write_file(base + "/var/log/syslog", content, kNow));
    REQUIRE(write_file(base + "/var/log/syslog.1", content, kNow - kDay));
    REQUIRE(write_file(base + "/var/log/syslog.2.gz", content, kNow - (8 * kDay)));
    REQUIRE(write_file(base + "/var/log/apt/term.log", content, kNow));
    REQUIRE(write_file(base + "/var/log/apt/history.log.1.gz", content, kNow - kDay));
    REQUIRE(write_file(base + journal + "/system.journal", content, kNow));
    REQUIRE(write_file(base + journal + "/system@" + kMachine + "-0000000000000001-00060a24181e4000.journal", content,
                       kNow - kDay));
    REQUIRE(write_file(base + journal + "/notes.txt", content, kNow));
    REQUIRE(::symlink("/etc/passwd", (base + "/var/log/link.log").c_str()) == 0);
    house::platform::SystemRoots roots{};
    roots.prefix = base;
    const lg::Found found{lg::find_logs(roots)};
    CHECK(found.unreadable == 0U);
    CHECK(!found.truncated);
    CHECK(found.logs.size() == 4U);  // syslog, term.log, history.log (copies only), the journal
    const lg::Log* const syslog{find(found.logs, "/var/log/syslog")};
    REQUIRE(syslog != nullptr);
    CHECK(syslog->current);
    CHECK(syslog->bytes > 0U);
    CHECK(syslog->rotated == 2U);
    CHECK(syslog->newest_rotation == kNow - kDay);
    const lg::Log* const history{find(found.logs, "/var/log/apt/history.log")};
    REQUIRE(history != nullptr);
    CHECK(!history->current);
    CHECK(history->rotated == 1U);
    const lg::Log* const journal_log{find(found.logs, journal)};
    REQUIRE(journal_log != nullptr);
    CHECK(journal_log->journal);
    CHECK(journal_log->rotated == 1U);
    CHECK(journal_log->oldest_entry == 1700000000);
    CHECK(find(found.logs, "/var/log/link.log") == nullptr);
    CHECK(find(found.logs, journal + "/notes.txt") == nullptr);
}

TEST_CASE(log_growth_check_keeps_samples_and_reports) {
    const test::TempDirectory folder{};
    const std::string& base{folder.path()};
    REQUIRE(make_folders(base, {"/var", "/var/log", "/etc", "/etc/logrotate.d", "/state"}));
    REQUIRE(write_file(base + "/var/log/app.log", std::string(9000U, 'x'), kNow));
    REQUIRE(write_file(base + "/var/log/app.log.1", std::string(100U, 'x'), kNow - kDay));
    REQUIRE(write_file(base + "/etc/logrotate.conf", "weekly\ninclude /etc/logrotate.d\n", kNow));
    REQUIRE(write_file(base + "/etc/logrotate.d/app", "/var/log/app.log {\n  daily\n}\n", kNow));
    lg::CheckOptions options{};
    options.roots.prefix = base;
    options.now = kNow;
    options.samples_file = base + "/state/log-sizes.txt";
    const lg::Report first{lg::check(options)};
    CHECK(first.samples_saved);
    CHECK(first.samples_runs == 1U);
    REQUIRE(first.logs.size() == 1U);
    CHECK(first.logs[0].source == lg::Source::kRotation);
    CHECK(first.logs[0].per_day == first.logs[0].bytes);
    CHECK(first.rotate.installed);
    CHECK(first.rotate.rules.size() == 1U);
    CHECK(first.advice.empty());
    // A second run two days later, the log grown: the samples give the rate.
    REQUIRE(write_file(base + "/var/log/app.log", std::string(9000U + 300000U, 'x'), kNow + (2 * kDay)));
    options.now = kNow + (2 * kDay);
    const lg::Report second{lg::check(options)};
    CHECK(second.samples_runs == 2U);
    REQUIRE(second.logs.size() == 1U);
    CHECK(second.logs[0].source == lg::Source::kSamples);
    CHECK(second.logs[0].span == 2 * kDay);
    const house::Expected<std::string> kept{house::core::read_small_file(options.samples_file, 1U << 20U)};
    REQUIRE(kept.has_value());
    CHECK(kept.value().find("/var/log/app.log\t") != std::string::npos);
    const std::string text{lg::render_text(second, 10U)};
    CHECK(text.find("/var/log/app.log (measured over 2 days; rotated copies: 1,") != std::string::npos);
    CHECK(text.find("logrotate: 1 rules") != std::string::npos);
    CHECK(text.find("Nothing to change") != std::string::npos);
    CHECK(text.find('{') == std::string::npos);
}

TEST_CASE(log_growth_span_and_source_texts) {
    CHECK(lg::span_text(60) == "1 hour");
    CHECK(lg::span_text(std::int64_t{5} * 3600) == "5 hours");
    CHECK(lg::span_text(3 * kDay) == "3 days");
    lg::Log log{};
    CHECK(lg::how_measured(log) == "only rotated copies: nothing writes it now");
    log.current = true;
    CHECK(lg::how_measured(log) == "no rate yet");
    log.source = lg::Source::kRotation;
    log.span = 2 * kDay;
    CHECK(lg::how_measured(log) == "since its last rotation, 2 days ago");
}
