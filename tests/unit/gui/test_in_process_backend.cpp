// The window's in-process backend, over a fixture session whose items live in the test's own temporary folder. No
// window is opened: the backend has no ImGui in it.

#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "core/handlers/builtin.hpp"
#include "core/model/item_builder.hpp"
#include "gui/in_process_backend.hpp"
#include "platform/fs_delete.hpp"
#include "takt/time/clock.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::gui::Event;
using house::gui::EventKind;
using house::gui::InProcessBackend;

namespace {

[[nodiscard]] bool write_text(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

[[nodiscard]] bool exists(const std::string& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

/// One item: <base>/cache, the test account's own.
class CacheProvider final : public house::core::ItemProvider {
public:
    explicit CacheProvider(std::string base) : base_{std::move(base)} {}
    [[nodiscard]] std::string_view id() const noexcept override {
        return "fixture";
    }
    void provide(const house::core::CatalogContext& context, house::core::ItemSink& sink) const override {
        for (const house::core::TargetUser& user : context.users) {
            house::core::ItemOwner owner{};
            owner.user = user.account.name;
            owner.uid = user.account.uid;
            owner.home = user.environment.home;
            sink.add(house::core::ItemBuilder{"test.cache", "Test cache", house::core::Group::kSafe}
                         .action("delete")
                         .probe("size")
                         .path(base_ + "/cache")
                         .owned_by(std::move(owner))
                         .take());
        }
    }

private:
    std::string base_;
};

/// The fixture system: passwd with this account as "tester", one local mount, and <base>/cache with a file.
struct Fixture final {
    test::TempDirectory folder;
    std::string base;

    Fixture() {
        const house::Expected<std::string> real{house::platform::real_path_of(folder.path() + "/x")};
        CHECK(real.has_value());
        base = real.value().substr(0U, real.value().size() - 2U);
        const std::string uid{std::to_string(::getuid())};
        for (const char* const name : {"/etc", "/proc", "/proc/self", "/home", "/cache"}) {
            CHECK(::mkdir((base + name).c_str(), 0700) == 0);
        }
        CHECK(write_text(base + "/etc/passwd", "tester:x:" + uid + ":" + uid + "::" + base + "/home:/bin/sh\n"));
        CHECK(write_text(base + "/proc/self/mountinfo", "22 1 8:1 / / rw - ext4 /dev/sda1 rw\n"));
        CHECK(write_text(base + "/cache/a.bin", "cached"));
    }

    [[nodiscard]] InProcessBackend::Opener opener() const {
        const std::string root{base};
        return [root](std::string& error) {
            house::core::Registries registries{};
            CHECK(house::core::register_builtin_handlers(registries) == takt::Status::kOk);
            CHECK(registries.providers.add(std::make_unique<CacheProvider>(root)) == takt::Status::kOk);
            house::core::SessionOptions options{};
            options.roots.prefix = root;
            options.use_process_variables = false;
            house::core::SessionError session_error{};
            std::unique_ptr<house::core::Session> session{
                house::core::Session::open(std::move(registries), options, session_error)};
            error = session_error.message;
            return session;
        };
    }
};

/// Polls a backend and hands out its events up to the one waited for; the rest of a poll is kept for the next wait
/// (several events often come in one poll).
class Poller final {
public:
    explicit Poller(InProcessBackend& backend) noexcept : backend_{&backend} {}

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
    InProcessBackend* backend_;
    std::deque<Event> kept_;
};

}  // namespace

TEST_CASE(backend_opens_scans_plans_and_cleans) {
    if (::geteuid() == 0U) {
        return;  // the fixture describes a user's run
    }
    const Fixture fixture{};
    InProcessBackend backend{fixture.opener(), std::string{}};
    Poller poller{backend};
    const std::vector<Event> opened{poller.wait_for(EventKind::kReady)};
    CHECK(!opened.back().info.root);

    const house::gui::RequestId scan{backend.scan(house::gui::ScanRequest{})};
    const std::vector<Event> scanned{poller.wait_for(EventKind::kScanDone)};
    REQUIRE(scanned.size() == 3U);
    CHECK(scanned[0].kind == EventKind::kScanStarted);
    CHECK(scanned[0].request == scan);
    REQUIRE(scanned[0].items.size() == 1U);
    CHECK(scanned[0].items[0].id == "test.cache@tester");
    CHECK(scanned[1].kind == EventKind::kMeasured);
    CHECK(scanned[1].measurement.state == house::core::MeasureState::kMeasured);
    CHECK(!scanned[2].cancelled);

    house::gui::PlanRequest request{};
    request.item_ids = {"test.cache@tester"};
    static_cast<void>(backend.plan(std::move(request)));
    const std::vector<Event> planned{poller.wait_for(EventKind::kPlanReady)};
    const house::core::Plan& plan{planned.back().plan};
    REQUIRE(plan.items.size() == 1U);
    CHECK(plan.items[0].roots.size() == 1U);
    CHECK(exists(fixture.base + "/cache/a.bin"));  // planning changes nothing

    static_cast<void>(backend.clean(plan.id, false));
    const std::vector<Event> cleaned{poller.wait_for(EventKind::kCleanDone)};
    REQUIRE(cleaned.size() == 3U);
    CHECK(cleaned[0].kind == EventKind::kItemStarted);
    CHECK(cleaned[0].message == "test.cache@tester");
    CHECK(cleaned[1].kind == EventKind::kItemCleaned);
    CHECK(cleaned[1].result.outcome == house::core::Outcome::kCleaned);
    CHECK(!exists(fixture.base + "/cache"));

    // The same plan, a second time: refused (each plan is used once).
    static_cast<void>(backend.clean(plan.id, false));
    const std::vector<Event> again{poller.wait_for(EventKind::kError)};
    CHECK(again.back().message.find("no plan") != std::string::npos);
}

TEST_CASE(backend_reports_an_engine_that_cannot_open) {
    InProcessBackend backend{[](std::string& error) {
                                 error = "the accounts of this system cannot be read";
                                 return std::unique_ptr<house::core::Session>{};
                             },
                             std::string{}};
    Poller poller{backend};
    const std::vector<Event> events{poller.wait_for(EventKind::kError)};
    CHECK(events.back().message == "the accounts of this system cannot be read");
}

TEST_CASE(backend_closes_while_work_is_queued) {
    if (::geteuid() == 0U) {
        return;
    }
    const Fixture fixture{};
    {
        InProcessBackend backend{fixture.opener(), std::string{}};
        for (int index{0}; index < 5; ++index) {
            static_cast<void>(backend.scan(house::gui::ScanRequest{}));
        }
        const house::gui::RequestId last{backend.scan(house::gui::ScanRequest{})};
        backend.cancel(last);
    }  // the destructor cancels and joins without deadlock
    CHECK(exists(fixture.base + "/cache/a.bin"));
}
