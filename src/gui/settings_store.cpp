#include "gui/settings_store.hpp"

#include <pwd.h>
#include <sys/types.h>
#include <unistd.h>

#include <array>
#include <utility>

#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "gui/settings_view.hpp"

namespace house::gui {

using core::fill;
using core::tr;

namespace {

/// Jobs one store runs in its life: far beyond any session of a person, the bound of the worker's loop.
constexpr std::uint64_t kMaxJobs{100000000U};
constexpr mode_t kFileMode{0600};
constexpr std::size_t kPasswdBuffer{16384U};

[[nodiscard]] std::string reason(const takt::Status status) {
    std::string text{tr("the file could not be written")};
    if (status == takt::Status::kPermissionDenied) {
        text = std::string{tr("permission denied")};
    } else if (status == takt::Status::kInvalidArgument) {
        text = std::string{tr("the folder or a link in its path is not usable")};
    } else if (status == takt::Status::kSystemError) {
        text = std::string{tr("a system error (a full disk?)")};
    } else if (status == takt::Status::kResourceLimit) {
        text = std::string{tr("the file is too large")};
    } else if (status == takt::Status::kNotSupported) {
        text = std::string{tr("it is made for a newer version of Housewerk")};
    } else {
        // The default sentence.
    }
    return text;
}

[[nodiscard]] StoreEvent failure(std::string message) {
    StoreEvent event{};
    event.kind = StoreEventKind::kFailed;
    event.message = std::move(message);
    return event;
}

/// Reads one text file of the user's: a missing file is the text @p when_missing.
[[nodiscard]] bool read_text(const std::string& path, const std::size_t limit, const char* const when_missing,
                             std::string& text, std::string& error) {
    const Expected<std::string> read{core::read_small_file(path, limit)};
    bool good{true};
    if (read.has_value()) {
        text = read.value();
    } else if (read.status() == takt::Status::kNotFound) {
        text = when_missing;
    } else {
        error = fill(tr("{0} cannot be read: {1}"), {path, reason(read.status())});
        good = false;
    }
    return good;
}

}  // namespace

SettingsStore::SettingsStore(Opener opener) : opener_{std::move(opener)} {
    worker_ = std::thread{[this]() { work(); }};
}

SettingsStore::~SettingsStore() {
    {
        const std::scoped_lock lock{mutex_};
        stopping_ = true;
        jobs_.clear();
    }
    wake_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void SettingsStore::enqueue(std::function<void()> job) {
    const std::scoped_lock lock{mutex_};
    jobs_.push_back(std::move(job));
    wake_.notify_one();
}

void SettingsStore::load() {
    enqueue([this]() { run_load(); });
}

void SettingsStore::save(SaveRequest request) {
    enqueue([this, request = std::move(request)]() { run_save(request); });
}

std::vector<StoreEvent> SettingsStore::poll() {
    const std::scoped_lock lock{mutex_};
    std::vector<StoreEvent> taken{};
    taken.swap(events_);
    return taken;
}

void SettingsStore::emit(StoreEvent event) {
    const std::scoped_lock lock{mutex_};
    events_.push_back(std::move(event));
}

void SettingsStore::work() {
    std::string error{};
    opened_ = opener_(setup_, error);
    StoreEvent first{};
    if (opened_) {
        first.kind = StoreEventKind::kOpened;
        first.setup = setup_;
    } else {
        first.kind = StoreEventKind::kOpenFailed;
        first.message = error.empty() ? std::string{tr("the folders of the settings could not be found")} : error;
    }
    emit(std::move(first));

    for (std::uint64_t round{0U}; round < kMaxJobs; ++round) {
        std::function<void()> job{};
        {
            std::unique_lock<std::mutex> lock{mutex_};
            wake_.wait(lock, [this]() noexcept { return stopping_ || !jobs_.empty(); });
            if (stopping_) {
                break;
            }
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        job();
    }
}

void SettingsStore::run_load() {
    if (!opened_) {
        emit(failure(std::string{tr("the settings cannot be loaded: their folders are not known")}));
        return;
    }
    StoreEvent event{};
    event.kind = StoreEventKind::kLoaded;
    std::string error{};
    const Expected<core::Settings> settings{core::load_settings(setup_.locations.settings_file)};
    if (!settings.has_value()) {
        emit(failure(fill(tr("{0} cannot be read: {1}"), {setup_.locations.settings_file, reason(settings.status())})));
        return;
    }
    event.document.settings.project_folders = settings.value().project_folders;
    event.document.settings.default_min_age_days = settings.value().default_min_age_days;
    event.document.settings.show_absent = settings.value().show_absent;
    event.document.settings.finder_items = settings.value().finder_items;
    if (!read_text(setup_.locations.exclusions_file, kMaxExclusionsText, "", event.document.exclusions, error) ||
        !read_text(setup_.locations.custom_items_file, kMaxCustomItemsText, kEmptyCustomItems,
                   event.document.custom_items, error)) {
        emit(failure(error));
        return;
    }
    emit(std::move(event));
}

void SettingsStore::run_save(const SaveRequest& request) {
    if (!opened_) {
        emit(failure(std::string{tr("nothing was saved: the folders of the settings are not known")}));
        return;
    }
    std::string written{};
    const auto note = [&written](const std::string_view what) {
        written += written.empty() ? "" : ", ";
        written += what;
    };
    // The files are written one by one; a failure says what was already written.
    const auto fail = [this, &written](const std::string& file, const takt::Status status) {
        std::string message{fill(tr("{0} was not saved: {1}"), {file, reason(status)})};
        message +=
            written.empty() ? std::string{tr("; nothing was written")} : fill(tr("; written before: {0}"), {written});
        emit(failure(std::move(message)));
    };
    if (request.write_settings) {
        // Start from what is on disk now, so ticks saved meanwhile (and the theme) are kept.
        Expected<core::Settings> current{core::load_settings(setup_.locations.settings_file)};
        if (!current.has_value()) {
            fail(setup_.locations.settings_file, current.status());
            return;
        }
        core::Settings settings{current.take()};
        settings.project_folders = request.settings.project_folders;
        settings.default_min_age_days = request.settings.default_min_age_days;
        settings.show_absent = request.settings.show_absent;
        settings.finder_items = request.settings.finder_items;
        const takt::Status status{core::save_settings(setup_.locations.settings_file, settings)};
        if (!takt::is_ok(status)) {
            fail(setup_.locations.settings_file, status);
            return;
        }
        note(tr("settings"));
    }
    if (request.write_exclusions) {
        const takt::Status status{
            core::write_file_atomically(setup_.locations.exclusions_file, request.exclusions, kFileMode)};
        if (!takt::is_ok(status)) {
            fail(setup_.locations.exclusions_file, status);
            return;
        }
        note(tr("exclusions"));
    }
    if (request.write_custom_items) {
        const takt::Status status{
            core::write_file_atomically(setup_.locations.custom_items_file, request.custom_items, kFileMode)};
        if (!takt::is_ok(status)) {
            fail(setup_.locations.custom_items_file, status);
            return;
        }
        note(tr("custom items"));
    }
    StoreEvent event{};
    event.kind = StoreEventKind::kSaved;
    event.message = written;
    emit(std::move(event));
}

bool open_user_locations(StoreSetup& setup, std::string& error) {
    // The home of the account running this process: getpwuid_r is safe next to the engine's own start-up.
    std::string name{};
    std::string home{};
    passwd entry{};
    passwd* found{nullptr};
    std::array<char, kPasswdBuffer> buffer{};
    if ((::getpwuid_r(::geteuid(), &entry, buffer.data(), buffer.size(), &found) == 0) && (found != nullptr)) {
        name = entry.pw_name;
        home = entry.pw_dir;
    }
    const platform::Variables variables{platform::process_variables()};
    if (home.empty()) {
        const auto variable{variables.find("HOME")};
        home = (variable != variables.end()) ? variable->second : std::string{};
    }
    Expected<platform::UserEnvironment> first{
        platform::make_user_environment(name, home, variables, std::string_view{})};
    if (!first.has_value()) {
        error = std::string{tr("this account has no usable home folder")};
        return false;
    }
    Expected<platform::UserEnvironment> second{
        platform::make_user_environment(name, home, variables, platform::read_user_dirs(first.value().config_home))};
    setup.environment = second.has_value() ? second.take() : first.take();
    setup.locations = core::user_locations(setup.environment);
    return true;
}

}  // namespace house::gui
