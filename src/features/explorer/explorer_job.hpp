/// @file explorer_job.hpp
/// @brief The explorer's work off the window's thread: an exploration on a thread of its own and, on another, the
///        small jobs that touch files (catalog lookups, opening a folder, excluding a path). The window starts and
///        cancels them and polls what they left, each frame, without ever waiting. No ImGui here: tests use it too.
///
/// Nothing in this file deletes anything.

#ifndef HOUSE_FEATURES_EXPLORER_EXPLORER_JOB_HPP
#define HOUSE_FEATURES_EXPLORER_EXPLORER_JOB_HPP

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "core/engine/session.hpp"
#include "features/explorer/explorer.hpp"
#include "platform/environment.hpp"
#include "takt/core/status.hpp"

namespace house::explorer {

/// What an exploration left, taken once with take_finished().
struct FinishedExploration final {
    takt::Status status{takt::Status::kOk};  ///< explore()'s status; the result is empty unless it is kOk
    std::string path;                        ///< what was explored
    std::shared_ptr<const ExploreResult> result;
};

/// The catalog items that cover a path or lie inside it, taken once with take_matches().
struct PathMatches final {
    std::string path;
    std::vector<CatalogMatch> matches;  ///< only items whose files are here (present())
    std::string error;                  ///< not empty when the catalog could not be opened
};

/// The outcome of opening a folder or excluding a path: a sentence for the window to show.
struct JobNote final {
    std::string text;
    bool failure{false};
};

/// Appends @p path to the exclusions file @p file (made when missing), checking it as the engine will read it
/// (@p environment is the user's). Does nothing when the line is there already.
/// @param message  set to a sentence for the user: what was done, or why not.
/// @return kOk (also when it was excluded already); kInvalidArgument for a path that cannot be a line of the file
///         (not absolute, a line break, a `$`) or that the engine would ignore; kSystemError when the file cannot be
///         read or written.
[[nodiscard]] takt::Status append_exclusion(std::string_view file, const platform::UserEnvironment& environment,
                                            std::string_view path, std::string& message);

class ExploreJob final {
public:
    /// Opens the engine's session (for the catalog and the exclusions file). Called on the small-jobs thread, once
    /// the first time it is needed (and again after a failure). Returns null with a sentence in its argument.
    using SessionOpener = std::function<std::unique_ptr<core::Session>(std::string& error)>;

    explicit ExploreJob(SessionOpener opener);
    ~ExploreJob();
    ExploreJob(const ExploreJob&) = delete;
    ExploreJob& operator=(const ExploreJob&) = delete;
    ExploreJob(ExploreJob&&) = delete;
    ExploreJob& operator=(ExploreJob&&) = delete;

    /// Starts exploring @p path (absolute, normalized). @return false when an exploration is running already.
    [[nodiscard]] bool start(std::string path);
    /// Asks the running exploration to stop; it then finishes with a partial, cancelled result.
    void cancel() noexcept;
    [[nodiscard]] bool running() const;
    /// @return the folder being read, as of a moment ago (updated a few times a second); empty when idle.
    [[nodiscard]] std::string current_folder() const;
    /// @return true once per finished exploration, with it in @p finished.
    [[nodiscard]] bool take_finished(FinishedExploration& finished);

    /// Looks up the catalog items that cover @p path or lie inside it. Only the latest request not yet started is
    /// kept.
    void request_matches(std::string path);
    [[nodiscard]] bool take_matches(PathMatches& matches);

    /// Opens the folder @p path (or the folder of a file) in the file manager, through `xdg-open`, without waiting for
    /// it.
    void open_folder(std::string path);
    /// Appends @p path to the user's exclusions file: it applies from the next scan of an engine that reads the file
    /// again (a restart of the window).
    void exclude_path(std::string path);
    /// @return true once per outcome of open_folder() and exclude_path(), oldest first.
    [[nodiscard]] bool take_note(JobNote& note);

private:
    enum class TaskKind : std::uint8_t { kOpen, kExclude };
    struct Task final {
        TaskKind kind{TaskKind::kOpen};
        std::string path;
    };

    void explore_main(const std::string& path);
    void small_jobs_main();
    void run_task(const Task& task);
    void run_matches(const std::string& path);
    [[nodiscard]] core::Session* session(std::string& error);
    void push_note(std::string text, bool failure);

    SessionOpener opener_;
    std::unique_ptr<core::Session> session_;  ///< the small-jobs thread only

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    bool running_{false};
    bool stopping_{false};
    std::string folder_;
    FinishedExploration finished_;
    bool has_finished_{false};
    std::vector<Task> tasks_;
    bool has_pending_matches_{false};
    std::string pending_matches_path_;
    PathMatches matches_;
    bool has_matches_{false};
    std::vector<JobNote> notes_;

    std::atomic<bool> cancel_{false};
    std::thread explore_thread_;
    std::thread small_thread_;
};

}  // namespace house::explorer

#endif  // HOUSE_FEATURES_EXPLORER_EXPLORER_JOB_HPP
