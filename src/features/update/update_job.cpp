#include "features/update/update_job.hpp"

#include <string_view>
#include <utility>
#include <vector>

#include "core/clock.hpp"
#include "core/store/locations.hpp"
#include "core/store/settings.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"
#include "platform/users.hpp"

namespace house::update {

using core::tr;

bool has_notice(const JobOutcome& outcome) noexcept {
    return outcome.checked && (outcome.result.outcome == Outcome::kNewer);
}

UpdateJob::UpdateJob(std::function<std::string()> file_for, std::function<CheckResult()> check,
                     const bool running_as_root)
    : file_for_{std::move(file_for)}, check_{std::move(check)}, running_as_root_{running_as_root} {}

UpdateJob::~UpdateJob() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool UpdateJob::load() {
    return start(false, false);
}

bool UpdateJob::set_enabled(const bool enabled) {
    return start(true, enabled);
}

bool UpdateJob::start(const bool change, const bool enabled) {
    {
        const std::scoped_lock lock{mutex_};
        if (busy_) {
            return false;
        }
        busy_ = true;
    }
    // The previous action's thread has finished (busy_ was false), so joining it does not wait.
    if (thread_.joinable()) {
        thread_.join();
    }
    thread_ = std::thread{[this, change, enabled]() { work(change, enabled); }};
    return true;
}

bool UpdateJob::busy() const {
    const std::scoped_lock lock{mutex_};
    return busy_;
}

std::uint64_t UpdateJob::finished() const {
    const std::scoped_lock lock{mutex_};
    return finished_;
}

JobOutcome UpdateJob::outcome() const {
    const std::scoped_lock lock{mutex_};
    return outcome_;
}

void UpdateJob::work(const bool change, const bool enabled) {
    JobOutcome out{};
    out.done = true;
    const std::string file{file_for_()};
    Expected<core::Settings> loaded{Expected<core::Settings>::failure(takt::Status::kNotFound)};
    if (!file.empty()) {
        loaded = core::load_settings(file);
    }
    if (!loaded.has_value()) {
        // A settings file of a newer Housewerk, or one that cannot be read, is left alone: nothing is written.
        out.ok = false;
        out.message = std::string{tr("The settings could not be read, so the update check stays off.")};
    } else {
        core::Settings settings{loaded.value()};
        if (change) {
            settings.update_check = enabled;
        }
        out.enabled = settings.update_check;
        const std::int64_t now{core::wall_now()};
        // Turning the setting on counts as due when no check was ever made; a recent check keeps the week.
        if (check_is_due(settings.update_check, running_as_root_, settings.last_update_check, now)) {
            out.result = check_();
            out.checked = true;
            settings.last_update_check = now;
        }
        if (change || out.checked) {
            if (!takt::is_ok(core::save_settings(file, settings))) {
                out.ok = false;
                out.message = std::string{tr("The settings could not be saved.")};
            }
        }
    }
    const std::scoped_lock lock{mutex_};
    outcome_ = std::move(out);
    ++finished_;
    busy_ = false;
}

std::string own_settings_file() {
    const platform::SystemRoots roots{};
    const Expected<std::vector<platform::Account>> accounts{platform::read_accounts(roots)};
    if (!accounts.has_value()) {
        return std::string{};
    }
    const platform::Identity identity{platform::current_identity()};
    const platform::Account* const account{platform::find_account(accounts.value(), identity.effective_uid)};
    if (account == nullptr) {
        return std::string{};
    }
    const Expected<platform::UserEnvironment> environment{platform::make_user_environment(
        account->name, account->home, platform::process_variables(), std::string_view{})};
    return environment.has_value() ? core::user_locations(environment.value()).settings_file : std::string{};
}

}  // namespace house::update
