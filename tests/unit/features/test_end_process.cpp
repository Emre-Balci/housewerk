// End process: what may never be ended (on made-up facts), ending a child this test forks itself (SIGTERM, and
// SIGKILL for one that ignores SIGTERM), a reused pid, the job's question, and the check's text and JSON.
// Nothing here signals a process the test did not start.

#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <string>
#include <thread>
#include <vector>

#include "features/processes/end_process.hpp"
#include "features/processes/processes_format.hpp"
#include "features/processes/processes_job.hpp"
#include "platform/proc.hpp"
#include "platform/process_handle.hpp"
#include "test_framework.hpp"

namespace processes = house::processes;
namespace platform = house::platform;

namespace {

/// Facts of an ordinary process of the same user, as seen from a window (pid 5000, shell 4000, sshd 3000).
[[nodiscard]] processes::EndFacts ordinary() {
    processes::EndFacts facts{};
    facts.pid = 7000;
    facts.uid = 1000U;
    facts.comm = "firefox";
    facts.self_pid = 5000;
    facts.self_uid = 1000U;
    facts.root = false;
    facts.self_session = 4000;
    facts.ancestors = {{4000, "bash"}, {3000, "sshd"}, {1, "systemd"}};
    return facts;
}

[[nodiscard]] bool refused(const processes::EndFacts& facts) {
    return !processes::refusal(facts).empty();
}

/// Forks a child that sleeps until a signal ends it; with @p ignore_term it ignores SIGTERM. Returns once the child
/// has set its signal handling up (a SIGTERM sent before that would meet the inherited setting). @return its pid.
[[nodiscard]] pid_t fork_sleeper(const bool ignore_term) {
    std::array<int, 2U> ready{-1, -1};
    CHECK(::pipe(ready.data()) == 0);
    struct sigaction ignore{};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    struct sigaction previous{};
    CHECK(::sigaction(SIGTERM, &ignore, &previous) == 0);  // inherited: the child starts with it ignored
    const pid_t child{::fork()};
    if (child == 0) {
        static_cast<void>(::close(ready[0]));
        struct sigaction wanted{};
        wanted.sa_handler = ignore_term ? SIG_IGN : SIG_DFL;
        sigemptyset(&wanted.sa_mask);
        static_cast<void>(::sigaction(SIGTERM, &wanted, nullptr));
        const char byte{'r'};
        const ssize_t written{::write(ready[1], &byte, 1U)};
        static_cast<void>(written);
        for (unsigned count{0U}; count < 600U; ++count) {  // at most a minute, whatever happens
            std::this_thread::sleep_for(std::chrono::seconds{1});
        }
        ::_exit(0);
    }
    CHECK(::sigaction(SIGTERM, &previous, nullptr) == 0);
    static_cast<void>(::close(ready[1]));
    char byte{0};
    const ssize_t got{::read(ready[0], &byte, 1U)};  // the child writes at once, or ends (then 0)
    static_cast<void>(got);
    static_cast<void>(::close(ready[0]));
    return child;
}

[[nodiscard]] std::uint64_t start_of(const pid_t pid) {
    const house::Expected<platform::ProcessStat> stat{platform::read_process_stat(platform::SystemRoots{}, pid)};
    return stat.has_value() ? stat.value().start_time_ticks : 0U;
}

[[nodiscard]] processes::EndContext self_context() {
    return processes::EndContext{::getpid(), ::getuid(), false};
}

}  // namespace

TEST_CASE(refusal_allows_an_ordinary_process_of_the_same_user) {
    CHECK(processes::refusal(ordinary()).empty());
    processes::EndFacts other{ordinary()};
    other.uid = 0U;
    other.root = true;  // root may end anyone's
    CHECK(processes::refusal(other).empty());
}

TEST_CASE(refusal_never_allows_init_kernel_threads_or_itself) {
    processes::EndFacts facts{ordinary()};
    facts.pid = 1;
    facts.comm = "whatever";
    CHECK(refused(facts));
    facts.root = true;
    CHECK(refused(facts));  // not even root
    facts = ordinary();
    facts.kernel_thread = true;
    facts.comm = "kworker/0:1";
    CHECK(refused(facts));
    facts = ordinary();
    facts.pid = 2;
    CHECK(refused(facts));
    facts = ordinary();
    facts.pid = facts.self_pid;
    CHECK(refused(facts));
    facts = ordinary();
    facts.pid = 0;
    CHECK(refused(facts));
    facts.pid = -5;
    CHECK(refused(facts));
}

TEST_CASE(refusal_protects_the_session_this_program_runs_in) {
    processes::EndFacts facts{ordinary()};
    facts.pid = 4000;  // the shell, the session's leader
    facts.comm = "bash";
    CHECK(refused(facts));
    facts.pid = 3000;  // the sshd above it
    facts.comm = "sshd";
    facts.self_session = 4001;  // not the leader any more: still an ancestor
    CHECK(refused(facts));
    facts.pid = 3500;  // an unrelated process with the same name as an ancestor is fine
    facts.comm = "bash";
    CHECK(!refused(facts));
}

TEST_CASE(refusal_protects_the_system_and_the_desktop_by_name) {
    const std::vector<std::string> names{
        "systemd", "systemd-logind", "systemd-journal", "dbus-daemon",  "dbus-broker", "dbus-broker-lau",
        "Xorg",    "Xwayland",       "gnome-shell",     "kwin_wayland", "sway",        "weston",
        "mutter",  "sshd",           "gdm-session-wor", "sddm"};
    for (const std::string& name : names) {
        processes::EndFacts facts{ordinary()};
        facts.comm = name;
        CHECK(refused(facts));
        facts.root = true;
        CHECK(refused(facts));
    }
    for (const char* const name : {"firefox", "bash", "python3", "sleep", "dbusmon", "systemctl-fake-no"}) {
        processes::EndFacts facts{ordinary()};
        facts.comm = name;
        CHECK(refused(facts) == (std::string{name}.rfind("systemd", 0U) == 0U));
    }
}

TEST_CASE(refusal_leaves_other_users_processes_to_root) {
    processes::EndFacts facts{ordinary()};
    facts.uid = 1001U;
    CHECK(refused(facts));
    CHECK(processes::refusal(facts).find("another user") != std::string::npos);
    facts.root = true;
    CHECK(!refused(facts));
}

TEST_CASE(end_process_reads_the_facts_of_a_live_process) {
    const pid_t child{fork_sleeper(false)};
    REQUIRE(child > 0);
    processes::EndFacts facts{};
    CHECK(processes::read_end_facts(platform::SystemRoots{}, child, ::getpid(), ::getuid(), false, facts));
    CHECK(facts.pid == child);
    CHECK(facts.uid == ::getuid());
    CHECK(!facts.kernel_thread);
    CHECK(!facts.ancestors.empty());
    CHECK(processes::refusal(facts).empty());
    CHECK(!processes::read_end_facts(platform::SystemRoots{}, 0x7ffffff0, ::getpid(), ::getuid(), false, facts));
    static_cast<void>(::kill(child, SIGKILL));
    static_cast<void>(::waitpid(child, nullptr, 0));
}

TEST_CASE(end_process_ends_a_child_with_sigterm) {
    const pid_t child{fork_sleeper(false)};
    REQUIRE(child > 0);
    const std::uint64_t start{start_of(child)};
    REQUIRE(start != 0U);
    const processes::EndResult result{
        processes::end_process(platform::SystemRoots{}, self_context(), child, start, std::chrono::seconds{10})};
    CHECK(result.outcome == processes::EndOutcome::kEnded);
    CHECK(result.ended());
    int status{0};
    CHECK(::waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status));
    CHECK(WTERMSIG(status) == SIGTERM);
    // Ending it again: nothing is there.
    const processes::EndResult again{
        processes::end_process(platform::SystemRoots{}, self_context(), child, start, std::chrono::milliseconds{100})};
    CHECK(again.ended());
    CHECK(again.outcome == processes::EndOutcome::kAlreadyGone);
}

TEST_CASE(process_handle_signals_the_process_it_opened_and_nothing_after_it_is_reaped) {
    const pid_t child{fork_sleeper(false)};
    REQUIRE(child > 0);
    platform::ProcessHandle handle{};
    CHECK(handle.open(child) == 0);
    CHECK(handle.signal(SIGTERM) == 0);
    int status{0};
    CHECK(::waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status));
    // Reaped: its number may belong to anyone now. Through a pidfd the signal goes nowhere (ESRCH); kill() would
    // reach a new owner of the number, which is why pinned() tells which one this kernel gave.
    if (handle.pinned()) {
        CHECK(handle.signal(0) == ESRCH);
    }
}

TEST_CASE(end_process_uses_sigkill_for_a_child_that_ignores_sigterm) {
    const pid_t child{fork_sleeper(true)};
    REQUIRE(child > 0);
    const std::uint64_t start{start_of(child)};
    REQUIRE(start != 0U);
    const processes::EndResult result{
        processes::end_process(platform::SystemRoots{}, self_context(), child, start, std::chrono::milliseconds{300})};
    CHECK(result.outcome == processes::EndOutcome::kEndedAfterKill);
    int status{0};
    CHECK(::waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status));
    CHECK(WTERMSIG(status) == SIGKILL);
}

TEST_CASE(end_process_refuses_a_reused_pid_and_what_must_not_end) {
    const pid_t child{fork_sleeper(false)};
    REQUIRE(child > 0);
    const std::uint64_t start{start_of(child)};
    const processes::EndResult changed{processes::end_process(platform::SystemRoots{}, self_context(), child,
                                                              start + 1U, std::chrono::milliseconds{100})};
    CHECK(changed.outcome == processes::EndOutcome::kChanged);
    CHECK(!changed.ended());
    // Still running: nothing was sent.
    CHECK(start_of(child) == start);
    // This program and its parent are refused before anything is sent (the start time is not even compared).
    const processes::EndResult self{processes::end_process(platform::SystemRoots{}, self_context(), ::getpid(),
                                                           start_of(::getpid()), std::chrono::milliseconds{100})};
    CHECK(self.outcome == processes::EndOutcome::kRefused);
    const processes::EndResult init{processes::end_process(platform::SystemRoots{}, self_context(), 1, start_of(1),
                                                           std::chrono::milliseconds{100})};
    CHECK((init.outcome == processes::EndOutcome::kRefused) || (init.outcome == processes::EndOutcome::kAlreadyGone));
    CHECK(init.outcome != processes::EndOutcome::kEnded);
    static_cast<void>(::kill(child, SIGKILL));
    static_cast<void>(::waitpid(child, nullptr, 0));
}

TEST_CASE(job_answers_whether_a_process_may_be_ended) {
    const pid_t child{fork_sleeper(false)};
    REQUIRE(child > 0);
    processes::ProcessesJob job{platform::SystemRoots{}, self_context()};
    REQUIRE(job.ask(child));
    for (unsigned wait{0U}; (wait < 3000U) && (job.view().asks == 0U); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    processes::JobView view{job.view()};
    CHECK(view.asks == 1U);
    CHECK(view.asked_pid == child);
    CHECK(!view.asked_gone);
    CHECK(view.refusal.empty());
    for (unsigned wait{0U}; (wait < 3000U) && job.busy(); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    REQUIRE(job.ask(::getpid()));
    for (unsigned wait{0U}; (wait < 3000U) && (job.view().asks < 2U); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    view = job.view();
    CHECK(view.asks == 2U);
    CHECK(!view.refusal.empty());
    for (unsigned wait{0U}; (wait < 3000U) && job.busy(); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    REQUIRE(job.end(child, start_of(child), std::chrono::seconds{10}));
    for (unsigned wait{0U}; (wait < 3000U) && (job.view().ends == 0U); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    CHECK(job.view().ended.outcome == processes::EndOutcome::kEnded);
    static_cast<void>(::waitpid(child, nullptr, 0));
}

TEST_CASE(check_text_and_json_describe_the_findings) {
    std::vector<processes::Finding> findings{};
    processes::Finding warning{};
    warning.kind = processes::FindingKind::kHighCpu;
    warning.severity = processes::Severity::kWarning;
    warning.pids = {10, 11, 12, 13, 14, 15};
    warning.name = "busy";
    warning.title = "Uses 2.4 cores";
    warning.detail = "It may be compiling \"something\".";
    findings.push_back(warning);
    processes::Finding note{};
    note.kind = processes::FindingKind::kStuck;
    note.severity = processes::Severity::kNote;
    note.pids = {20};
    note.name = "nfs";
    note.title = "Stuck";
    note.detail = "d.";
    findings.push_back(note);
    processes::CheckSummary summary{};
    summary.seconds = 3.0;
    summary.processes = 250U;
    summary.root = false;
    summary.has_sockets = true;
    CHECK(processes::has_serious(findings));
    CHECK(!processes::has_serious({note}));
    CHECK(processes::pids_text(warning.pids) == "pids 10, 11, 12, 13 and 2 more");
    CHECK(processes::pids_text({20}) == "pid 20");
    const std::string text{processes::render_check_text(findings, summary)};
    CHECK(text.find("worth a look, not proof") != std::string::npos);
    CHECK(text.find("Warning\n") != std::string::npos);
    CHECK(text.find("Note\n") != std::string::npos);
    CHECK(text.find("Warning") < text.find("Note\n"));
    CHECK(text.find("busy (pids 10, 11, 12, 13 and 2 more): Uses 2.4 cores") != std::string::npos);
    CHECK(text.find("need root") != std::string::npos);
    const std::string json{processes::render_check_json(findings, summary)};
    CHECK(json.find("\"schema\": 1") != std::string::npos);
    CHECK(json.find("\"kind\": \"high-cpu\"") != std::string::npos);
    CHECK(json.find("\"severity\": \"warning\"") != std::string::npos);
    CHECK(json.find("\"pids\": [10, 11, 12, 13, 14, 15]") != std::string::npos);
    CHECK(json.find("\\\"something\\\"") != std::string::npos);
    CHECK(json.find("\"processes\": 250") != std::string::npos);
    CHECK(json.find("\"notes\"") != std::string::npos);
    summary.root = true;
    CHECK(processes::render_check_text({}, summary).find("Nothing stands out") != std::string::npos);
}

TEST_CASE(signals_are_offered_in_order_and_read_by_name_or_number) {
    const std::vector<processes::SignalInfo> infos{processes::signal_infos()};
    REQUIRE(infos.size() == 9U);
    CHECK(infos.front().signal == processes::Signal::kTerm);  // the gentle one first
    CHECK(infos[4].title == "SIGKILL");
    for (const processes::SignalInfo& info : infos) {
        CHECK(!info.what.empty());
        processes::Signal parsed{processes::Signal::kUsr2};
        CHECK(processes::parse_signal(info.name, parsed));
        CHECK(parsed == info.signal);
    }
    processes::Signal signal{processes::Signal::kTerm};
    CHECK(processes::parse_signal("SIGKILL", signal));
    CHECK(signal == processes::Signal::kKill);
    CHECK(processes::parse_signal("Stop", signal));
    CHECK(signal == processes::Signal::kStop);
    CHECK(processes::parse_signal(std::to_string(SIGCONT), signal));
    CHECK(signal == processes::Signal::kCont);
    for (const char* const bad : {"", "sig", "segv", "SIGSEGV", "11", "99", "term "}) {
        CHECK(!processes::parse_signal(bad, signal));
    }
}

TEST_CASE(send_signal_pauses_and_resumes_a_child) {
    const pid_t child{fork_sleeper(false)};
    REQUIRE(child > 0);
    const std::uint64_t start{start_of(child)};
    REQUIRE(start != 0U);
    const platform::SystemRoots roots{};
    const processes::EndResult stopped{
        processes::send_signal(roots, self_context(), child, start, processes::Signal::kStop, std::chrono::seconds{5})};
    CHECK(stopped.outcome == processes::EndOutcome::kStopped);
    CHECK(stopped.done());
    CHECK(stopped.message.find("SIGCONT") != std::string::npos);
    const processes::EndResult resumed{
        processes::send_signal(roots, self_context(), child, start, processes::Signal::kCont, std::chrono::seconds{5})};
    CHECK(resumed.outcome == processes::EndOutcome::kResumed);
    CHECK(::kill(child, SIGKILL) == 0);
    int status{0};
    CHECK(::waitpid(child, &status, 0) == child);
}

TEST_CASE(send_signal_reports_whether_the_process_ended) {
    const platform::SystemRoots roots{};
    // SIGINT ends a sleeper that does not handle it.
    const pid_t plain{fork_sleeper(false)};
    REQUIRE(plain > 0);
    const processes::EndResult ended{processes::send_signal(roots, self_context(), plain, start_of(plain),
                                                            processes::Signal::kInt, std::chrono::seconds{5})};
    CHECK(ended.outcome == processes::EndOutcome::kEnded);
    CHECK(ended.message.find("SIGINT") != std::string::npos);
    int status{0};
    CHECK(::waitpid(plain, &status, 0) == plain);
    CHECK(WIFSIGNALED(status));
    CHECK(WTERMSIG(status) == SIGINT);
    // SIGTERM to one that ignores it: delivered, and it still runs; nothing more is sent (unlike End process).
    const pid_t stubborn{fork_sleeper(true)};
    REQUIRE(stubborn > 0);
    const processes::EndResult kept{processes::send_signal(roots, self_context(), stubborn, start_of(stubborn),
                                                           processes::Signal::kTerm, std::chrono::milliseconds{200})};
    CHECK(kept.outcome == processes::EndOutcome::kSent);
    CHECK(kept.done());
    CHECK(kept.message.find("still runs") != std::string::npos);
    CHECK(::kill(stubborn, 0) == 0);  // alive
    CHECK(::kill(stubborn, SIGKILL) == 0);
    CHECK(::waitpid(stubborn, &status, 0) == stubborn);
}

TEST_CASE(send_signal_refuses_a_reused_pid_and_what_must_not_be_signalled) {
    const platform::SystemRoots roots{};
    const processes::EndResult init{processes::send_signal(roots, self_context(), 1, start_of(1),
                                                           processes::Signal::kStop, std::chrono::milliseconds{100})};
    CHECK(init.outcome == processes::EndOutcome::kRefused);
    CHECK(!init.done());
    const processes::EndResult self{processes::send_signal(roots, self_context(), ::getpid(), start_of(::getpid()),
                                                           processes::Signal::kKill, std::chrono::milliseconds{100})};
    CHECK(self.outcome == processes::EndOutcome::kRefused);
    const pid_t child{fork_sleeper(false)};
    REQUIRE(child > 0);
    const processes::EndResult changed{processes::send_signal(
        roots, self_context(), child, start_of(child) + 1U, processes::Signal::kKill, std::chrono::milliseconds{100})};
    CHECK(changed.outcome == processes::EndOutcome::kChanged);
    CHECK(::kill(child, 0) == 0);  // nothing was sent
    CHECK(::kill(child, SIGKILL) == 0);
    int status{0};
    CHECK(::waitpid(child, &status, 0) == child);
}
