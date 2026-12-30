/// @file update_job.hpp
/// @brief The window's update setting and weekly check on a thread of its own (the window's thread never touches a
///        file or waits for the network): read the setting, run the check when it is due, change the setting. One
///        action at a time; the window polls the outcome.

#ifndef HOUSE_FEATURES_UPDATE_UPDATE_JOB_HPP
#define HOUSE_FEATURES_UPDATE_UPDATE_JOB_HPP

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "features/update/update.hpp"

namespace house::update {

struct JobOutcome final {
    bool done{false};     ///< an action has ended
    bool ok{true};        ///< the settings file could be read (and written)
    bool enabled{false};  ///< the setting `update_check`
    bool checked{false};  ///< a check ran in the last action
    CheckResult result;   ///< the check, when one ran
    std::string message;  ///< what went wrong with the settings file
};

/// "The window has a newer version to tell about": the last check found one.
[[nodiscard]] bool has_notice(const JobOutcome& outcome) noexcept;

class UpdateJob final {
public:
    /// @p file_for names the settings file on the worker thread; @p check asks GitHub there (check_online() in the
    /// window; a fake in tests); @p running_as_root is true for root, which never checks by itself.
    UpdateJob(std::function<std::string()> file_for, std::function<CheckResult()> check, bool running_as_root);
    /// Waits for the running action to end.
    ~UpdateJob();
    UpdateJob(const UpdateJob&) = delete;
    UpdateJob& operator=(const UpdateJob&) = delete;
    UpdateJob(UpdateJob&&) = delete;
    UpdateJob& operator=(UpdateJob&&) = delete;

    /// Reads the setting and, when it is on and a week has passed since the last check, checks. @return false while
    /// another action runs.
    [[nodiscard]] bool load();
    /// Stores the setting, and checks at once when it was just turned on and a check is due. @return false while
    /// another action runs.
    [[nodiscard]] bool set_enabled(bool enabled);

    [[nodiscard]] bool busy() const;
    /// @return how many actions have ended: the window copies outcome() only when this changes.
    [[nodiscard]] std::uint64_t finished() const;
    [[nodiscard]] JobOutcome outcome() const;

private:
    [[nodiscard]] bool start(bool change, bool enabled);
    void work(bool change, bool enabled);

    std::function<std::string()> file_for_;
    std::function<CheckResult()> check_;
    bool running_as_root_;
    mutable std::mutex mutex_;
    bool busy_{false};
    std::uint64_t finished_{0U};
    JobOutcome outcome_;
    std::thread thread_;
};

/// @return the settings file of the account this process runs as; empty when it cannot be found.
[[nodiscard]] std::string own_settings_file();

}  // namespace house::update

#endif  // HOUSE_FEATURES_UPDATE_UPDATE_JOB_HPP
