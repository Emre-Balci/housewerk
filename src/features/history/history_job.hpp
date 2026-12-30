/// @file history_job.hpp
/// @brief Reads the history file on a thread of its own, for the window (whose thread never touches a file); the
///        window polls the result. One read at a time.

#ifndef HOUSE_FEATURES_HISTORY_HISTORY_JOB_HPP
#define HOUSE_FEATURES_HISTORY_HISTORY_JOB_HPP

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "features/history/history_rows.hpp"

namespace house::history {

class HistoryJob final {
public:
    /// @p file_for names the history file on the worker thread (own_history_file() in the window; a test's file).
    explicit HistoryJob(std::function<std::string()> file_for);
    /// Waits for the running read to end.
    ~HistoryJob();
    HistoryJob(const HistoryJob&) = delete;
    HistoryJob& operator=(const HistoryJob&) = delete;
    HistoryJob(HistoryJob&&) = delete;
    HistoryJob& operator=(HistoryJob&&) = delete;

    /// Starts a read. @return false while another one runs.
    [[nodiscard]] bool refresh();
    [[nodiscard]] bool busy() const;
    /// @return how many reads have ended: the window copies result() only when this changes.
    [[nodiscard]] std::uint64_t finished() const;
    /// @return the result of the last read once it ended (done false before).
    [[nodiscard]] HistoryLoad result() const;

private:
    void work();

    std::function<std::string()> file_for_;
    mutable std::mutex mutex_;
    bool busy_{false};
    std::uint64_t finished_{0U};
    HistoryLoad result_;
    std::thread thread_;
};

}  // namespace house::history

#endif  // HOUSE_FEATURES_HISTORY_HISTORY_JOB_HPP
