/// @file log.hpp
/// @brief Housewerk's own log: one line per event in `housewerk.log`, rotated by size.
///
/// "2026-12-08T02:01:56Z info message". Lines come from engine threads, so writing is serialized by a mutex. A log
/// that cannot be written (a read-only disk, a full one) never stops a clean: the failure is counted, and the
/// front end may show the count.

#ifndef HOUSE_CORE_STORE_LOG_HPP
#define HOUSE_CORE_STORE_LOG_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

namespace house::core {

enum class LogLevel : std::uint8_t {
    kDebug,
    kInfo,
    kWarning,
    kError,
};

/// @return "debug", "info", "warning" or "error".
[[nodiscard]] std::string_view log_level_name(LogLevel level) noexcept;

class Log final {
public:
    /// The log lives in @p folder (absolute; made, with its parents, when the first line is written). When
    /// `housewerk.log` would pass @p max_bytes it becomes `housewerk.log.1`, that one `.2`... up to `.<keep>`; the
    /// oldest is dropped. With @p keep 0 the old content is simply dropped.
    explicit Log(std::string folder, std::size_t max_bytes = kDefaultMaxBytes, std::uint32_t keep = kDefaultKeep);
    ~Log() = default;
    Log(const Log&) = delete;
    Log& operator=(const Log&) = delete;
    Log(Log&&) = delete;
    Log& operator=(Log&&) = delete;

    static constexpr std::size_t kDefaultMaxBytes{static_cast<std::size_t>(1U) << 20U};
    static constexpr std::uint32_t kDefaultKeep{3U};
    /// Longer messages are cut: a line is never huge.
    static constexpr std::size_t kMaxMessageBytes{4096U};
    /// Most rotated files kept, whatever was asked.
    static constexpr std::uint32_t kMaxKeep{100U};

    /// Appends a line. Newlines in @p message become spaces. Thread-safe. Failure is counted, never reported.
    void write(LogLevel level, std::string_view message);

    /// @return how many lines could not be written.
    [[nodiscard]] std::uint64_t failures() const noexcept {
        return failures_.load();
    }

    [[nodiscard]] const std::string& folder() const noexcept {
        return folder_;
    }

private:
    [[nodiscard]] bool append(std::string_view line);

    std::string folder_;
    std::size_t max_bytes_;
    std::uint32_t keep_;
    std::mutex mutex_;
    std::atomic<std::uint64_t> failures_{0U};
};

}  // namespace house::core

#endif  // HOUSE_CORE_STORE_LOG_HPP
