// The settings panel's worker: loads and saves the three files inside a temporary folder, never anywhere else.

#include <sys/stat.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/handlers/builtin.hpp"
#include "core/store/settings.hpp"
#include "gui/settings_store.hpp"
#include "platform/environment.hpp"
#include "takt/time/clock.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::gui::SaveRequest;
using house::gui::SettingsStore;
using house::gui::StoreEvent;
using house::gui::StoreEventKind;

namespace {

[[nodiscard]] bool write_text(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

[[nodiscard]] std::string read_text(const std::string& path) {
    std::string text{};
    std::FILE* const stream{std::fopen(path.c_str(), "r")};
    if (stream != nullptr) {
        std::array<char, 4096> buffer{};
        const std::size_t count{std::fread(buffer.data(), 1U, buffer.size(), stream)};
        text.assign(buffer.data(), count);
        static_cast<void>(std::fclose(stream));
    }
    return text;
}

/// The user's home is a folder inside the test's own temporary folder, so the files go nowhere else.
struct Fixture final {
    test::TempDirectory folder;
    std::string home;

    Fixture() : home{folder.path() + "/home"} {}

    [[nodiscard]] SettingsStore::Opener opener() const {
        const std::string root{home};
        return [root](house::gui::StoreSetup& setup, std::string& error) {
            house::Expected<house::platform::UserEnvironment> environment{
                house::platform::make_user_environment("tester", root, house::platform::Variables{}, "")};
            if (!environment.has_value()) {
                error = "no home";
                return false;
            }
            setup.environment = environment.take();
            setup.locations = house::core::user_locations(setup.environment);
            auto registries{std::make_shared<house::core::Registries>()};
            CHECK(house::core::register_builtin_handlers(*registries) == takt::Status::kOk);
            setup.registries = std::move(registries);
            return true;
        };
    }
};

class Poller final {
public:
    explicit Poller(SettingsStore& store) noexcept : store_{&store} {}

    /// Waits for an event of @p kind (at most 20 s), keeping the ones after it for the next wait.
    [[nodiscard]] StoreEvent wait_for(const StoreEventKind kind) {
        const takt::TimePoint deadline{takt::MonotonicClock::now() + std::chrono::seconds{20}};
        StoreEvent found{};
        bool done{false};
        while (!done && (takt::MonotonicClock::now() < deadline)) {
            if (kept_.empty()) {
                for (StoreEvent& event : store_->poll()) {
                    kept_.push_back(std::move(event));
                }
            }
            while (!done && !kept_.empty()) {
                if (kept_.front().kind == kind) {
                    found = std::move(kept_.front());
                    done = true;
                }
                kept_.pop_front();
            }
            if (!done) {
                std::this_thread::sleep_for(std::chrono::milliseconds{5});
            }
        }
        CHECK(done);
        return found;
    }

private:
    SettingsStore* store_;
    std::deque<StoreEvent> kept_;
};

}  // namespace

TEST_CASE(settings_store_loads_defaults_when_no_file_exists) {
    const Fixture fixture{};
    SettingsStore store{fixture.opener()};
    Poller poller{store};
    const StoreEvent opened{poller.wait_for(StoreEventKind::kOpened)};
    CHECK(opened.setup.locations.config_dir == fixture.home + "/.config/housewerk");
    store.load();
    const StoreEvent loaded{poller.wait_for(StoreEventKind::kLoaded)};
    CHECK(loaded.document.settings.project_folders.empty());
    CHECK(loaded.document.exclusions.empty());
    CHECK(loaded.document.custom_items == house::gui::kEmptyCustomItems);
}

TEST_CASE(settings_store_saves_the_changed_files_and_keeps_the_ticks) {
    const Fixture fixture{};
    SettingsStore store{fixture.opener()};
    Poller poller{store};
    const StoreEvent opened{poller.wait_for(StoreEventKind::kOpened)};
    const house::core::StoreLocations& where{opened.setup.locations};

    // A settings file with ticks and a theme, which the panel does not edit.
    house::core::Settings before{};
    before.checked = {"a.item"};
    before.unchecked = {"b.item"};
    before.theme = "light";
    CHECK(house::core::save_settings(where.settings_file, before) == takt::Status::kOk);

    SaveRequest request{};
    request.write_settings = true;
    request.settings.project_folders = {"/srv/code"};
    request.settings.default_min_age_days = 7U;
    request.settings.show_absent = true;
    request.write_exclusions = true;
    request.exclusions = "~/keep\n";
    store.save(std::move(request));
    const StoreEvent saved{poller.wait_for(StoreEventKind::kSaved)};
    CHECK(saved.message == "settings, exclusions");
    CHECK(read_text(where.exclusions_file) == "~/keep\n");
    struct stat info{};
    CHECK(::stat(where.exclusions_file.c_str(), &info) == 0);
    CHECK((info.st_mode & 0777U) == 0600U);
    CHECK(::stat(where.custom_items_file.c_str(), &info) != 0);  // not changed, so not written

    const house::Expected<house::core::Settings> after{house::core::load_settings(where.settings_file)};
    REQUIRE(after.has_value());
    CHECK(after.value().project_folders == std::vector<std::string>{"/srv/code"});
    CHECK(after.value().default_min_age_days == 7U);
    CHECK(after.value().show_absent);
    CHECK(after.value().checked == before.checked);
    CHECK(after.value().unchecked == before.unchecked);
    CHECK(after.value().theme == "light");

    store.load();
    const StoreEvent loaded{poller.wait_for(StoreEventKind::kLoaded)};
    CHECK(loaded.document.exclusions == "~/keep\n");
    CHECK(loaded.document.settings.default_min_age_days == 7U);
}

TEST_CASE(settings_store_makes_the_config_folder_private) {
    const Fixture fixture{};
    SettingsStore store{fixture.opener()};
    Poller poller{store};
    const StoreEvent opened{poller.wait_for(StoreEventKind::kOpened)};
    SaveRequest request{};
    request.write_custom_items = true;
    request.custom_items = house::gui::kEmptyCustomItems;
    store.save(std::move(request));
    static_cast<void>(poller.wait_for(StoreEventKind::kSaved));
    struct stat info{};
    REQUIRE(::stat(opened.setup.locations.config_dir.c_str(), &info) == 0);
    CHECK((info.st_mode & 0777U) == 0700U);
}

TEST_CASE(settings_store_refuses_to_load_a_broken_settings_file_and_does_not_overwrite_it) {
    const Fixture fixture{};
    SettingsStore store{fixture.opener()};
    Poller poller{store};
    const StoreEvent opened{poller.wait_for(StoreEventKind::kOpened)};
    CHECK(house::core::save_settings(opened.setup.locations.settings_file, house::core::Settings{}) ==
          takt::Status::kOk);
    CHECK(write_text(opened.setup.locations.settings_file, "{ not json"));
    store.load();
    const StoreEvent failed{poller.wait_for(StoreEventKind::kFailed)};
    CHECK(failed.message.find("settings.json") != std::string::npos);

    SaveRequest request{};
    request.write_settings = true;
    store.save(std::move(request));
    const StoreEvent not_saved{poller.wait_for(StoreEventKind::kFailed)};
    CHECK(not_saved.message.find("nothing was written") != std::string::npos);
    CHECK(read_text(opened.setup.locations.settings_file) == "{ not json");
}

TEST_CASE(settings_store_reports_an_opener_that_fails) {
    SettingsStore store{[](house::gui::StoreSetup&, std::string& error) {
        error = "this account has no usable home folder";
        return false;
    }};
    Poller poller{store};
    const StoreEvent failed{poller.wait_for(StoreEventKind::kOpenFailed)};
    CHECK(failed.message == "this account has no usable home folder");
    store.load();
    static_cast<void>(poller.wait_for(StoreEventKind::kFailed));
}
