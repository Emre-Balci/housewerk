#include "features/explorer/explorer_job.hpp"

#include <sys/stat.h>

#include <chrono>
#include <cstddef>
#include <utility>

#include "core/guards/exclusions.hpp"
#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"
#include "platform/spawn.hpp"
#include "takt/time/deadline.hpp"

namespace house::explorer {

using core::fill;
using core::tr;

namespace {

/// The most the worker threads handle in a life of the window: the bound of their loops.
constexpr std::uint64_t kMaxRounds{100000000U};
/// How often the folder being read is published for the window.
constexpr std::chrono::milliseconds kProgressEvery{100};
/// The longest exclusions file read (the same as `housewerk exclusions`).
constexpr std::size_t kMaxExclusionsBytes{std::size_t{1U} << 20U};
constexpr mode_t kPrivateFile{0600U};
/// How long the shell that starts the file manager may take: it returns at once, the file manager runs on.
constexpr std::chrono::seconds kLaunchTimeout{10};

/// @return whether the file's lines (split at '\n') contain @p line.
[[nodiscard]] bool has_line(const std::string& text, const std::string_view line) {
    bool found{false};
    std::size_t begin{0U};
    // One pass per line of the file, which is at most kMaxExclusionsBytes long.
    while (!found && (begin <= text.size())) {
        std::size_t end{text.find('\n', begin)};
        if (end == std::string::npos) {
            end = text.size();
        }
        std::string_view entry{std::string_view{text}.substr(begin, end - begin)};
        if (!entry.empty() && (entry.back() == '\r')) {
            entry.remove_suffix(1U);
        }
        found = entry == line;
        begin = end + 1U;
    }
    return found;
}

/// @return the folder to open for @p path: itself when it is a folder, otherwise its parent.
[[nodiscard]] std::string folder_to_open(const std::string& path) {
    struct stat info{};
    std::string folder{path};
    if ((::stat(path.c_str(), &info) != 0) || !S_ISDIR(info.st_mode)) {
        const std::size_t slash{path.rfind('/')};
        folder = ((slash == std::string::npos) || (slash == 0U)) ? std::string{"/"} : path.substr(0U, slash);
    }
    return folder;
}

}  // namespace

takt::Status append_exclusion(const std::string_view file, const platform::UserEnvironment& environment,
                              const std::string_view path, std::string& message) {
    const std::string line{path};
    if (line.empty() || (line.front() != '/') || (line.find_first_of("\r\n$") != std::string::npos) ||
        (line.back() == ' ') || (line.find_first_of('\0') != std::string::npos)) {
        message = fill(tr("This path cannot be written as a line of the exclusions file: {0}"), {line});
        return takt::Status::kInvalidArgument;
    }
    // Check the one line as the engine will read it: what it would ignore is refused here.
    const core::Exclusions parsed{core::Exclusions::parse(line, environment)};
    if (!parsed.ignored().empty() || parsed.paths().empty()) {
        message = fill(tr("The exclusions file would not accept {0}"), {line});
        return takt::Status::kInvalidArgument;
    }
    const Expected<std::string> existing{core::read_small_file(file, kMaxExclusionsBytes)};
    if (!existing.has_value() && (existing.status() != takt::Status::kNotFound)) {
        message = fill(tr("{0} cannot be read"), {file});
        return takt::Status::kSystemError;
    }
    std::string content{existing.has_value() ? existing.value() : std::string{}};
    if (has_line(content, line)) {
        message = fill(tr("{0} is excluded already"), {line});
        return takt::Status::kOk;
    }
    if (!content.empty() && (content.back() != '\n')) {
        content += "\n";
    }
    content += line + "\n";
    if (!takt::is_ok(core::write_file_atomically(file, content, kPrivateFile))) {
        message = fill(tr("{0} cannot be written"), {file});
        return takt::Status::kSystemError;
    }
    message = fill(tr("Excluded {0}. The change applies the next time the engine reads the exclusions (restart "
                      "Housewerk)."),
                   {line});
    return takt::Status::kOk;
}

ExploreJob::ExploreJob(SessionOpener opener) : opener_{std::move(opener)} {
    small_thread_ = std::thread{[this]() { small_jobs_main(); }};
}

ExploreJob::~ExploreJob() {
    cancel_.store(true);
    {
        const std::scoped_lock lock{mutex_};
        stopping_ = true;
    }
    wake_.notify_all();
    if (explore_thread_.joinable()) {
        explore_thread_.join();
    }
    if (small_thread_.joinable()) {
        small_thread_.join();
    }
}

bool ExploreJob::start(std::string path) {
    {
        const std::scoped_lock lock{mutex_};
        if (running_ || stopping_) {
            return false;
        }
        running_ = true;
        folder_.clear();
    }
    // The previous thread has finished (running_ was false after its last use of the lock).
    if (explore_thread_.joinable()) {
        explore_thread_.join();
    }
    cancel_.store(false);
    explore_thread_ = std::thread{[this, path = std::move(path)]() { explore_main(path); }};
    return true;
}

void ExploreJob::cancel() noexcept {
    cancel_.store(true);
}

bool ExploreJob::running() const {
    const std::scoped_lock lock{mutex_};
    return running_;
}

std::string ExploreJob::current_folder() const {
    const std::scoped_lock lock{mutex_};
    return folder_;
}

bool ExploreJob::take_finished(FinishedExploration& finished) {
    const std::scoped_lock lock{mutex_};
    if (!has_finished_) {
        return false;
    }
    finished = std::move(finished_);
    finished_ = FinishedExploration{};
    has_finished_ = false;
    return true;
}

void ExploreJob::explore_main(const std::string& path) {
    ExploreOptions options{};
    options.cancel = &cancel_;
    options.swap_files = read_swap_files();
    takt::Deadline next{takt::Deadline::after(kProgressEvery)};
    options.on_folder = [this, &next](const std::string_view folder) {
        if (next.expired()) {
            next = takt::Deadline::after(kProgressEvery);
            const std::scoped_lock lock{mutex_};
            folder_ = std::string{folder};
        }
    };
    std::shared_ptr<ExploreResult> result{std::make_shared<ExploreResult>()};
    FinishedExploration finished{};
    finished.path = path;
    finished.status = explore(path, options, *result);
    if (takt::is_ok(finished.status)) {
        finished.result = std::move(result);
    }
    const std::scoped_lock lock{mutex_};
    finished_ = std::move(finished);
    has_finished_ = true;
    folder_.clear();
    running_ = false;
}

void ExploreJob::request_matches(std::string path) {
    {
        const std::scoped_lock lock{mutex_};
        pending_matches_path_ = std::move(path);
        has_pending_matches_ = true;
    }
    wake_.notify_one();
}

bool ExploreJob::take_matches(PathMatches& matches) {
    const std::scoped_lock lock{mutex_};
    if (!has_matches_) {
        return false;
    }
    matches = std::move(matches_);
    matches_ = PathMatches{};
    has_matches_ = false;
    return true;
}

void ExploreJob::open_folder(std::string path) {
    {
        const std::scoped_lock lock{mutex_};
        tasks_.push_back(Task{TaskKind::kOpen, std::move(path)});
    }
    wake_.notify_one();
}

void ExploreJob::exclude_path(std::string path) {
    {
        const std::scoped_lock lock{mutex_};
        tasks_.push_back(Task{TaskKind::kExclude, std::move(path)});
    }
    wake_.notify_one();
}

bool ExploreJob::take_note(JobNote& note) {
    const std::scoped_lock lock{mutex_};
    if (notes_.empty()) {
        return false;
    }
    note = std::move(notes_.front());
    notes_.erase(notes_.begin());
    return true;
}

void ExploreJob::push_note(std::string text, const bool failure) {
    const std::scoped_lock lock{mutex_};
    notes_.push_back(JobNote{std::move(text), failure});
}

core::Session* ExploreJob::session(std::string& error) {
    if (session_ == nullptr) {
        session_ = opener_(error);
        if ((session_ == nullptr) && error.empty()) {
            error = std::string{tr("the catalog could not be opened")};
        }
    }
    return session_.get();
}

void ExploreJob::small_jobs_main() {
    // One round per request of the window; the loop ends when the destructor sets stopping_.
    for (std::uint64_t round{0U}; round < kMaxRounds; ++round) {
        Task task{};
        std::string matches_path{};
        bool matches{false};
        {
            std::unique_lock<std::mutex> lock{mutex_};
            wake_.wait(lock, [this]() { return stopping_ || !tasks_.empty() || has_pending_matches_; });
            if (stopping_) {
                break;
            }
            if (!tasks_.empty()) {
                task = std::move(tasks_.front());
                tasks_.erase(tasks_.begin());
            } else {
                matches_path = std::move(pending_matches_path_);
                has_pending_matches_ = false;
                matches = true;
            }
        }
        if (matches) {
            run_matches(matches_path);
        } else {
            run_task(task);
        }
    }
}

void ExploreJob::run_matches(const std::string& path) {
    PathMatches answer{};
    answer.path = path;
    core::Session* const open{session(answer.error)};
    if (open != nullptr) {
        for (CatalogMatch& match : catalog_matches(path, open->items(), open->catalog().users)) {
            if (present(match)) {
                answer.matches.push_back(std::move(match));
            }
        }
    }
    const std::scoped_lock lock{mutex_};
    matches_ = std::move(answer);
    has_matches_ = true;
}

void ExploreJob::run_task(const Task& task) {
    if (task.kind == TaskKind::kOpen) {
        const Expected<std::string> opener{platform::find_program("xdg-open")};
        const Expected<std::string> shell{platform::find_program("sh")};
        if (!opener.has_value() || !shell.has_value()) {
            push_note(std::string{tr("xdg-open is not installed: the folder cannot be opened from here")}, true);
            return;
        }
        // A shell starts xdg-open in the background and returns at once: a file manager that stays in the
        // foreground until it is closed neither blocks this thread nor is cut short by the timeout.
        platform::SpawnOptions options{};
        options.arguments = {shell.value(), "-c",           R"("$1" "$2" >/dev/null 2>&1 &)",
                             "sh",          opener.value(), folder_to_open(task.path)};
        options.environment = platform::sanitized_environment(
            platform::process_variables(),
            {"HOME", "DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS",
             "XDG_CURRENT_DESKTOP", "XDG_DATA_DIRS", "XDG_SESSION_TYPE", "DESKTOP_SESSION"});
        options.timeout = kLaunchTimeout;
        platform::SpawnResult result{};
        const takt::Status status{platform::run_program(options, result)};
        if (takt::is_ok(status) && result.succeeded()) {
            push_note(fill(tr("Asked the file manager to open {0}"), {options.arguments.back()}), false);
        } else {
            push_note(fill(tr("The file manager could not be started for {0}"), {options.arguments.back()}), true);
        }
        return;
    }
    std::string error{};
    core::Session* const open{session(error)};
    if (open == nullptr) {
        push_note(fill(tr("Cannot exclude: {0}"), {error}), true);
    } else if (open->catalog().users.empty()) {
        push_note(std::string{tr("Cannot exclude: this account has no usable home folder")}, true);
    } else {
        std::string message{};
        const takt::Status status{append_exclusion(open->locations().exclusions_file,
                                                   open->catalog().users.front().environment, task.path, message)};
        push_note(std::move(message), !takt::is_ok(status));
    }
}

}  // namespace house::explorer
