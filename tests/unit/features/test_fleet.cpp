// fleet: the server lists, the ssh command, how each way of failing is told, the totals and the JSON, and whole runs
// against a stand-in for ssh (a shell script in the test's own folder) that answers for some servers and fails for
// others. Nothing connects anywhere.

#include <sys/stat.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "core/summary.hpp"
#include "features/fleet/fleet.hpp"
#include "features/fleet/fleet_format.hpp"
#include "features/fleet/fleet_job.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace fl = house::fleet;
using house::core::MachineSummary;

namespace {

constexpr std::uint64_t kGiB{std::uint64_t{1U} << 30U};

[[nodiscard]] MachineSummary sample(const std::string& host, const std::uint64_t bytes) {
    MachineSummary summary{};
    summary.host = host;
    summary.version = "9.9.9";
    summary.root = true;
    summary.time = 1800000000;
    summary.bytes = bytes;
    summary.items = 3U;
    summary.groups.push_back(house::core::SummaryGroup{"safe", bytes, 3U});
    summary.file_systems.push_back(house::core::SummaryFileSystem{"/", 100U * kGiB, 40U * kGiB});
    summary.file_systems.push_back(house::core::SummaryFileSystem{"/var", 10U * kGiB, kGiB});
    return summary;
}

[[nodiscard]] house::platform::SpawnResult exited(const int code, const std::string& output,
                                                  const std::string& errors) {
    house::platform::SpawnResult result{};
    result.exit_code = code;
    result.output = output;
    result.errors = errors;
    return result;
}

/// A stand-in for ssh: answers with a summary for servers whose name starts with "good", fails as ssh does for
/// "down", and as sudo does when asked to sudo on "strict".
[[nodiscard]] bool write_fake_ssh(const std::string& path, const std::string& json) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    if (stream == nullptr) {
        return false;
    }
    const std::string script{
        "#!/bin/sh\n"
        "while [ \"$1\" != \"--\" ]; do shift; done\n"
        "shift\n"
        "host=\"$1\"; shift\n"
        "case \"$host\" in\n"
        "  good*) cat <<'JSON'\n" +
        json +
        "\nJSON\n"
        "  ;;\n"
        "  slow) sleep 30; echo '{}' ;;\n"
        "  strict) if [ \"$1\" = sudo ]; then echo 'sudo: a password is required' >&2; exit 1; fi;"
        " echo '{}' ;;\n"
        "  *) echo \"ssh: Could not resolve hostname $host\" >&2; exit 255 ;;\n"
        "esac\n"};
    const std::size_t written{std::fwrite(script.data(), 1U, script.size(), stream)};
    return (std::fclose(stream) == 0) && (written == script.size()) && (::chmod(path.c_str(), 0700) == 0);
}

/// Waits (at most 20 s) for @p job to finish its task.
[[nodiscard]] bool wait_idle(const fl::FleetJob& job) {
    for (int round{0}; round < 2000; ++round) {
        if (!job.busy()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    return false;
}

}  // namespace

TEST_CASE(fleet_hosts_files_and_lists) {
    std::vector<std::string> hosts{};
    std::vector<std::string> problems{};
    fl::parse_hosts(
        "# servers\nweb1\n\n  db1.example.org   # the database\nroot@web2 extra words\nweb1\n"
        "bad;name\n-oProxyCommand=x\n",
        hosts, problems);
    CHECK(hosts == (std::vector<std::string>{"web1", "db1.example.org", "root@web2"}));
    CHECK(problems.size() == 2U);
    hosts.clear();
    problems.clear();
    fl::parse_host_list("a, b c,,a", hosts, problems);
    CHECK(hosts == (std::vector<std::string>{"a", "b", "c"}));
    CHECK(problems.empty());
}

TEST_CASE(fleet_ssh_command_is_fixed_words) {
    const std::vector<std::string> plain{fl::ssh_arguments("web1", false, "/usr/bin/ssh")};
    REQUIRE(plain.size() == 17U);
    CHECK(plain[0] == "/usr/bin/ssh");
    CHECK(plain[1] == "-T");
    CHECK(plain[3] == "BatchMode=yes");
    CHECK(plain[12] == "--");
    CHECK(plain[13] == "web1");
    CHECK(plain[14] == "housewerk");
    CHECK(plain[15] == "summary");
    CHECK(plain[16] == "--json");
    const std::vector<std::string> sudo{fl::ssh_arguments("web1", true, "/usr/bin/ssh")};
    REQUIRE(sudo.size() == 19U);
    CHECK(sudo[14] == "sudo");
    CHECK(sudo[15] == "-n");
    const house::platform::Variables environment{
        fl::ssh_environment({{"HOME", "/home/a"}, {"SSH_AUTH_SOCK", "/run/a"}, {"LD_PRELOAD", "x"}})};
    CHECK(environment.size() == 2U);
    CHECK(environment.count("LD_PRELOAD") == 0U);
}

TEST_CASE(fleet_each_failure_is_told) {
    const std::string json{house::core::summary_json(sample("web1", kGiB), 0U)};
    const fl::HostResult good{fl::interpret("web1", false, takt::Status::kOk, exited(0, json, ""))};
    CHECK(good.answered);
    CHECK(good.summary.bytes == kGiB);
    const fl::HostResult ssh{
        fl::interpret("web1", false, takt::Status::kOk,
                      exited(255, "", "Warning: something\nroot@web1: Permission denied (publickey).\n"))};
    CHECK(!ssh.answered);
    CHECK(ssh.problem.find("ssh: root@web1: Permission denied") == 0U);
    CHECK(ssh.problem.find("known_hosts") != std::string::npos);
    const fl::HostResult resolve{
        fl::interpret("x", false, takt::Status::kOk, exited(255, "", "ssh: Could not resolve hostname x\n"))};
    CHECK(resolve.problem == "ssh: Could not resolve hostname x");
    const fl::HostResult sudo{
        fl::interpret("x", true, takt::Status::kOk, exited(1, "", "sudo: a password is required\n"))};
    CHECK(sudo.problem.find("sudo asks for a password") == 0U);
    const fl::HostResult missing{
        fl::interpret("x", false, takt::Status::kOk, exited(127, "", "sh: housewerk: not found\n"))};
    CHECK(missing.problem.find("not installed") != std::string::npos);
    const fl::HostResult older{
        fl::interpret("x", false, takt::Status::kOk, exited(2, "", "error: unknown command \"summary\"\n"))};
    CHECK(older.problem.find("older") != std::string::npos);
    const fl::HostResult garbage{fl::interpret("x", false, takt::Status::kOk, exited(0, "hello", ""))};
    CHECK(!garbage.answered);
    std::string newer{json};
    newer.replace(newer.find("\"summary\":1"), 11U, "\"summary\":7");
    const fl::HostResult future{fl::interpret("x", false, takt::Status::kOk, exited(0, newer, ""))};
    CHECK(future.problem.find("newer format") != std::string::npos);
    house::platform::SpawnResult slow{};
    slow.timed_out = true;
    CHECK(fl::interpret("x", false, takt::Status::kOk, slow).problem.find("no answer in time") == 0U);
    CHECK(!fl::interpret("x", false, takt::Status::kNotFound, exited(0, json, "")).answered);
}

TEST_CASE(fleet_totals_rows_and_json) {
    std::vector<fl::HostResult> results(3U);
    results[0].destination = "web1";
    results[0].answered = true;
    results[0].summary = sample("web1", 2U * kGiB);
    results[0].summary.restart.services = 2U;
    results[1].destination = "db";
    results[1].answered = true;
    results[1].summary = sample("db.internal", kGiB);
    results[1].summary.restart.reboot = true;
    results[1].summary.complete = false;
    results[2].destination = "down";
    results[2].problem = "ssh: no";
    const fl::Totals totals{fl::add_up(results)};
    CHECK(totals.answered == 2U);
    CHECK(totals.failed == 1U);
    CHECK(totals.bytes == 3U * kGiB);
    CHECK(totals.groups.at("safe") == 3U * kGiB);
    CHECK(totals.need_restart == 1U);
    CHECK(totals.need_reboot == 1U);
    CHECK(totals.incomplete == 1U);
    const fl::LowestSpace lowest{fl::lowest_space(results[0].summary)};
    CHECK(lowest.mount == "/var");
    CHECK(lowest.percent == 10U);
    const fl::Row web{fl::row_of(results[0])};
    CHECK(web.server == "web1");
    CHECK(web.lowest_space == "/var 10% free");
    CHECK(web.restarts == "2 services");
    CHECK(web.reboot == "no");
    const fl::Row db{fl::row_of(results[1])};
    CHECK(db.server == "db (db.internal)");
    CHECK(db.could_free == "1.0 GiB (stopped)");
    CHECK(db.reboot == "needed");
    CHECK(fl::row_of(results[2]).problem == "ssh: no");
    const std::string text{fl::totals_text(totals)};
    CHECK(text.find("2 servers answered, 1 did not.") == 0U);
    CHECK(text.find("(safe 3.0 GiB)") != std::string::npos);
    CHECK(fl::headings().size() == 5U);
    const std::string json{fl::render_json(results)};
    CHECK(json.find("\"fleet\": 1") != std::string::npos);
    CHECK(json.find("\"problem\": \"ssh: no\"") != std::string::npos);
    CHECK(json.find("\"need_reboot\": 1") != std::string::npos);
}

TEST_CASE(fleet_runs_every_server_and_keeps_their_order) {
    const test::TempDirectory folder{};
    const std::string ssh{folder.path() + "/ssh"};
    REQUIRE(write_fake_ssh(ssh, house::core::summary_json(sample("answering", kGiB), 2U)));
    fl::FleetOptions options{};
    options.hosts = {"good1", "down", "good2", "strict", "good3"};
    options.parallel = 2U;
    options.timeout = std::chrono::seconds{30};
    options.ssh_program = ssh;
    options.environment = {{"PATH", "/usr/bin:/bin"}};
    const std::vector<fl::HostResult> results{fl::run_fleet(options)};
    REQUIRE(results.size() == 5U);
    CHECK(results[0].destination == "good1");
    CHECK(results[0].answered);
    CHECK(results[0].summary.host == "answering");
    CHECK(!results[1].answered);
    CHECK(results[1].problem == "ssh: Could not resolve hostname down");
    CHECK(results[2].answered);
    CHECK(!results[3].answered);  // "{}" is not a summary
    CHECK(results[4].answered);
    options.sudo = true;
    options.hosts = {"strict"};
    const std::vector<fl::HostResult> sudo{fl::run_fleet(options)};
    REQUIRE(sudo.size() == 1U);
    CHECK(sudo[0].problem.find("sudo asks for a password") == 0U);
    options.hosts.clear();
    CHECK(fl::run_fleet(options).empty());
}

TEST_CASE(fleet_job_loads_recent_asks_and_stops) {
    const test::TempDirectory folder{};
    const std::string ssh{folder.path() + "/ssh"};
    REQUIRE(write_fake_ssh(ssh, house::core::summary_json(sample("answering", kGiB), 2U)));
    fl::FleetJob job{[]() { return std::vector<std::string>{"good1", "web2"}; }, ssh};
    REQUIRE(job.load_recent());
    REQUIRE(wait_idle(job));
    CHECK(job.view().recent_loaded);
    CHECK(job.view().recent == (std::vector<std::string>{"good1", "web2"}));
    // A bad request asks nothing and says why.
    fl::FleetRequest bad{};
    bad.servers = "good1";
    bad.hosts_file = "relative/hosts";
    REQUIRE(job.start(bad));
    REQUIRE(wait_idle(job));
    CHECK(job.view().runs == 0U);
    CHECK(job.view().problems.size() == 1U);
    // A run.
    fl::FleetRequest request{};
    request.servers = "good1, down";
    REQUIRE(job.start(request));
    REQUIRE(wait_idle(job));
    fl::FleetView view{job.view()};
    CHECK(view.runs == 1U);
    CHECK(view.problems.empty());
    REQUIRE(view.results.size() == 2U);
    CHECK(view.results[0].answered);
    CHECK(!view.results[1].answered);
    // Stop ends a slow server's ssh.
    request.servers = "slow";
    REQUIRE(job.start(request));
    CHECK(!job.start(request));  // one task at a time
    std::this_thread::sleep_for(std::chrono::milliseconds{200});
    job.stop();
    REQUIRE(wait_idle(job));
    view = job.view();
    CHECK(view.runs == 2U);
    CHECK(view.cancelled);
    REQUIRE(view.results.size() == 1U);
    CHECK(view.results[0].problem == "cancelled");
}
