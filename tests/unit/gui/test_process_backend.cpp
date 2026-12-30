// The window's backend for an engine in another process, against /bin/sh scripts that answer as the server does
// (the server's own lines are tested with the client's decoder in tests/unit/server). Nothing is deleted anywhere.

#include <chrono>
#include <csignal>
#include <cstdio>
#include <deque>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "gui/process_backend.hpp"
#include "gui/switching_backend.hpp"
#include "takt/time/clock.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::gui::Backend;
using house::gui::Event;
using house::gui::EventKind;
using house::gui::ProcessBackend;
using house::gui::ProcessCommand;

namespace {

/// A server that says hello, answers scan, plan and clean with canned lines, and ends on shutdown.
constexpr const char* kFakeServer{R"SH(
printf '{"type":"hello","protocol":1,"version":"0.0.0","uid":4242,"host":"fake","snapshot_tool":"snapper","snapshot_program":"/usr/bin/snapper"}\n'
while read -r line; do
  id=$(printf '%s' "$line" | sed 's/^{"id":\([0-9]*\).*/\1/')
  case "$line" in
    *'"method":"scan"'*)
      printf '{"id":%s,"event":"started","items":[{"id":"a.cache","name":"A cache","group":"safe","scope":"user","tags":["x"],"paths":["/tmp/a"],"checked_by_default":true,"count_in_total":true}]}\n' "$id"
      printf '{"id":%s,"event":"measured","index":0,"item":{"id":"a.cache","state":"measured","bytes":4096,"files":2,"upper_bound":false,"note":""}}\n' "$id"
      printf '{"id":%s,"result":{"schema":1,"cancelled":false,"items":[],"total_bytes":4096}}\n' "$id" ;;
    *'"method":"plan"'*)
      printf '{"id":%s,"result":{"schema":1,"plan":{"id":"p1","created":1,"expires":2,"dry_run":true,"estimated_bytes":4096,"items":[{"id":"a.cache","estimated_bytes":4096,"roots":[{"path":"/tmp/a","action":"delete","bytes":4096,"files":2}],"commands":[],"edits":[],"skipped":[{"path":"/tmp/b","reason":"excluded","detail":""}]}]}}}\n' "$id" ;;
    *'"snapshot":true'*)
      printf '{"id":%s,"event":"snapshot","program":"/usr/bin/snapper"}\n' "$id"
      printf '{"id":%s,"error":{"code":"snapshot-failed","message":"the snapshot failed, so nothing was cleaned: no space"}}\n' "$id" ;;
    *'"method":"clean"'*)
      printf '{"id":%s,"event":"item-started","item_id":"a.cache"}\n' "$id"
      printf '{"id":%s,"event":"cleaned","summary":{"dry_run":true,"cancelled":false,"freed_bytes":0,"removed_bytes":4096,"items":[{"id":"a.cache","outcome":"dry-run","removed_bytes":4096,"files":2,"errors":0,"kept":0,"needs_restart":false,"message":""}]}}\n' "$id"
      printf '{"id":%s,"result":{"schema":1,"summary":{"dry_run":true,"cancelled":false,"freed_bytes":0,"removed_bytes":4096,"items":[]}}}\n' "$id" ;;
    *'"method":"cancel"'*)
      printf '{"id":%s,"result":{}}\n' "$id" ;;
    *'"method":"shutdown"'*)
      printf '{"id":%s,"result":{}}\n' "$id"; exit 0 ;;
    *)
      printf '{"id":%s,"error":{"code":"unknown-method","message":"no such method"}}\n' "$id" ;;
  esac
done
)SH"};

/// Ignores SIGPIPE while alive, as the window does from start-up.
class IgnoreSigpipe final {
public:
    IgnoreSigpipe() noexcept : previous_{std::signal(SIGPIPE, SIG_IGN)} {}
    ~IgnoreSigpipe() {
        static_cast<void>(std::signal(SIGPIPE, previous_));
    }
    IgnoreSigpipe(const IgnoreSigpipe&) = delete;
    IgnoreSigpipe& operator=(const IgnoreSigpipe&) = delete;
    IgnoreSigpipe(IgnoreSigpipe&&) = delete;
    IgnoreSigpipe& operator=(IgnoreSigpipe&&) = delete;

private:
    void (*previous_)(int);
};

[[nodiscard]] ProcessCommand shell(const std::string& script, const std::uint32_t hello_seconds = 20U) {
    ProcessCommand command{};
    command.arguments = {"/bin/sh", "-c", script};
    command.environment = {{"PATH", "/usr/bin:/bin"}};
    command.label = "test engine";
    command.hello_seconds = hello_seconds;
    return command;
}

/// Polls a backend and hands out its events up to the one waited for; the rest of a poll is kept for the next wait
/// (several events often come in one poll).
class Poller final {
public:
    explicit Poller(Backend& backend) noexcept : backend_{&backend} {}

    /// Waits until an event of @p kind arrives (at most 20 s). @return the events up to it, that one last.
    [[nodiscard]] std::vector<Event> wait_for(const EventKind kind) {
        std::vector<Event> seen{};
        const takt::TimePoint deadline{takt::MonotonicClock::now() + std::chrono::seconds{20}};
        bool found{false};
        while (!found && (takt::MonotonicClock::now() < deadline)) {
            if (kept_.empty()) {
                for (Event& event : backend_->poll()) {
                    kept_.push_back(std::move(event));
                }
            }
            while (!found && !kept_.empty()) {
                found = kept_.front().kind == kind;
                seen.push_back(std::move(kept_.front()));
                kept_.pop_front();
            }
            if (!found) {
                std::this_thread::sleep_for(std::chrono::milliseconds{5});
            }
        }
        CHECK(found);
        return seen;
    }

    /// @return the events not handed out yet, and those of one more poll.
    [[nodiscard]] std::vector<Event> rest() {
        for (Event& event : backend_->poll()) {
            kept_.push_back(std::move(event));
        }
        std::vector<Event> taken{std::make_move_iterator(kept_.begin()), std::make_move_iterator(kept_.end())};
        kept_.clear();
        return taken;
    }

private:
    Backend* backend_;
    std::deque<Event> kept_;
};

}  // namespace

TEST_CASE(process_backend_speaks_the_protocol) {
    const IgnoreSigpipe ignore{};
    ProcessBackend backend{shell(kFakeServer)};
    // A request sent before the hello waits for it.
    const house::gui::RequestId scan{backend.scan(house::gui::ScanRequest{{house::core::Group::kSafe}})};
    Poller poller{backend};
    const std::vector<Event> opened{poller.wait_for(EventKind::kReady)};
    CHECK(opened.back().info.uid == 4242U);
    CHECK(!opened.back().info.root);
    CHECK(opened.back().info.host == "fake");
    CHECK(opened.back().info.label == "test engine");
    CHECK(opened.back().info.snapshot_tool == "snapper");

    const std::vector<Event> scanned{poller.wait_for(EventKind::kScanDone)};
    REQUIRE(scanned.size() == 3U);
    CHECK(scanned[0].kind == EventKind::kScanStarted);
    CHECK(scanned[0].request == scan);
    REQUIRE(scanned[0].items.size() == 1U);
    CHECK(scanned[0].items[0].name == "A cache");
    CHECK(scanned[0].items[0].checked_by_default);
    CHECK(scanned[0].items[0].has_tag("x"));
    CHECK(scanned[1].kind == EventKind::kMeasured);
    CHECK(scanned[1].measurement.bytes == 4096U);
    CHECK(!scanned[2].cancelled);

    house::gui::PlanRequest request{};
    request.item_ids = {"a.cache"};
    request.dry_run = true;
    static_cast<void>(backend.plan(std::move(request)));
    const std::vector<Event> planned{poller.wait_for(EventKind::kPlanReady)};
    const house::core::Plan& plan{planned.back().plan};
    CHECK(plan.id == "p1");
    REQUIRE(plan.items.size() == 1U);
    REQUIRE(plan.items[0].roots.size() == 1U);
    CHECK(plan.items[0].roots[0].path == "/tmp/a");
    REQUIRE(plan.items[0].skipped.size() == 1U);
    CHECK(plan.items[0].skipped[0].reason == house::core::SkipReason::kExcluded);

    // A snapshot that fails: nothing cleaned, said so.
    static_cast<void>(backend.clean(plan.id, true));
    const std::vector<Event> refused{poller.wait_for(EventKind::kSnapshotFailed)};
    REQUIRE(refused.size() == 2U);
    CHECK(refused[0].kind == EventKind::kSnapshotStarted);
    CHECK(refused[0].message == "/usr/bin/snapper");
    CHECK(refused[1].message.find("no space") != std::string::npos);

    static_cast<void>(backend.clean(plan.id, false));
    const std::vector<Event> cleaned{poller.wait_for(EventKind::kCleanDone)};
    REQUIRE(cleaned.size() == 3U);
    CHECK(cleaned[0].kind == EventKind::kItemStarted);
    CHECK(cleaned[0].message == "a.cache");
    CHECK(cleaned[1].kind == EventKind::kItemCleaned);
    CHECK(cleaned[1].result.outcome == house::core::Outcome::kDryRun);
    CHECK(cleaned.back().summary.dry_run);

    // A cancel's own answer is not an event of the window.
    backend.cancel(scan);
    std::this_thread::sleep_for(std::chrono::milliseconds{200});
    CHECK(poller.rest().empty());
}

TEST_CASE(process_backend_reports_an_engine_that_does_not_start) {
    const IgnoreSigpipe ignore{};
    {
        // Ends without a hello, as pkexec does when the person cancels the password prompt.
        ProcessBackend backend{shell("exit 126")};
        Poller poller{backend};
        const std::vector<Event> events{poller.wait_for(EventKind::kError)};
        CHECK(events.back().request == 0U);
        CHECK(events.back().message.find("test engine") != std::string::npos);
    }
    {
        ProcessCommand missing{shell("")};
        missing.arguments = {"/nonexistent/housewerk", "serve", "--stdio"};
        ProcessBackend backend{std::move(missing)};
        Poller poller{backend};
        const std::vector<Event> events{poller.wait_for(EventKind::kError)};
        CHECK(events.back().request == 0U);
    }
    {
        ProcessBackend backend{shell(R"(printf '{"type":"hello","protocol":99,"uid":0,"host":"h"}\n'; sleep 5)")};
        Poller poller{backend};
        const std::vector<Event> events{poller.wait_for(EventKind::kError)};
        CHECK(events.back().message.find("protocol") != std::string::npos);
    }
}

TEST_CASE(process_backend_reports_an_engine_that_ends) {
    const IgnoreSigpipe ignore{};
    ProcessBackend backend{shell(R"(printf '{"type":"hello","protocol":1,"uid":1,"host":"h"}\n'; read -r line)")};
    Poller poller{backend};
    static_cast<void>(poller.wait_for(EventKind::kReady));
    static_cast<void>(backend.scan(house::gui::ScanRequest{}));
    const std::vector<Event> events{poller.wait_for(EventKind::kError)};
    CHECK(events.back().request == 0U);
    CHECK(events.back().message.find("ended") != std::string::npos);
}

TEST_CASE(switching_backend_drops_the_old_engine_and_its_events) {
    const IgnoreSigpipe ignore{};
    house::gui::SwitchingBackend backend{std::make_unique<ProcessBackend>(shell(kFakeServer))};
    Poller poller{backend};
    static_cast<void>(poller.wait_for(EventKind::kReady));
    static_cast<void>(backend.scan(house::gui::ScanRequest{}));
    // Replaced at once: whatever the first engine still sends is not seen.
    ProcessCommand second{shell(kFakeServer)};
    second.label = "second engine";
    backend.replace(std::make_unique<ProcessBackend>(std::move(second)));
    Poller after{backend};
    const std::vector<Event> events{after.wait_for(EventKind::kReady)};
    REQUIRE(events.size() == 1U);
    CHECK(events.back().info.label == "second engine");
    const house::gui::RequestId scan{backend.scan(house::gui::ScanRequest{})};
    const std::vector<Event> scanned{after.wait_for(EventKind::kScanDone)};
    CHECK(scanned.front().request == scan);
}
