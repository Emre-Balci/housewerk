/// @file log_limits.hpp
/// @brief The limits that keep logs in check (docs/FEATURES.md, 9, item 7): journald's (journald.conf and its
///        drop-ins) and logrotate's rules, and advice on the limits to set, from how fast each log grows.
///
/// Advice only: Housewerk never writes these files. The advice names the file to make or change and its lines.

#ifndef HOUSE_FEATURES_LOG_GROWTH_LOG_LIMITS_HPP
#define HOUSE_FEATURES_LOG_GROWTH_LOG_LIMITS_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "features/log_growth/log_growth.hpp"
#include "platform/system_roots.hpp"

namespace house::loggrowth {

inline constexpr std::uint64_t kMiB{std::uint64_t{1U} << 20U};
inline constexpr std::uint64_t kGiB{std::uint64_t{1U} << 30U};
/// journald's default SystemMaxUse: 10% of the file system, at most this.
inline constexpr std::uint64_t kJournalDefaultCap{4U * kGiB};
/// The days of journal a suggested SystemMaxUse keeps.
inline constexpr std::uint64_t kJournalDaysWanted{30U};
/// A journal limit that keeps fewer days than this is called short.
inline constexpr std::uint64_t kJournalDaysShort{7U};
/// A log without a logrotate rule gets advice from this size, or this growth a day.
inline constexpr std::uint64_t kUnrotatedBytes{64U * kMiB};
inline constexpr std::uint64_t kUnrotatedPerDay{16U * kMiB};
/// A rule that lets one file reach this before it is rotated gets a `maxsize`.
inline constexpr std::uint64_t kLargeRotation{512U * kMiB};

/// @return the bytes of a journald or logrotate size ("512M", "4G", "100k", "1048576"; K, M, G, T in powers of
///         1024, any case, an optional "B"); false when @p text is not one.
[[nodiscard]] bool parse_size(std::string_view text, std::uint64_t& bytes) noexcept;

/// @return the seconds of a systemd time span ("1month", "2 weeks", "5d", "36h", "3600"); false when not one.
[[nodiscard]] bool parse_timespan(std::string_view text, std::int64_t& seconds) noexcept;

/// journald's settings that bound the journal.
struct JournaldLimits final {
    bool max_use_set{false};
    std::uint64_t max_use{0U};      ///< SystemMaxUse=, when set
    std::string max_use_file;       ///< the file that set it
    std::int64_t max_retention{0};  ///< MaxRetentionSec=, seconds; 0 when not set
    std::string storage{"auto"};    ///< Storage=
};

/// Applies the [Journal] settings in @p text (one journald.conf file, @p file its name) to @p limits.
void apply_journald(std::string_view text, std::string_view file, JournaldLimits& limits);

/// Reads journald.conf (/etc/systemd, else /usr/lib/systemd) and the drop-ins of /usr/lib, /run and /etc
/// (journald.conf.d/*.conf; a name in /etc hides the same name elsewhere, /run hides /usr/lib) in name order.
[[nodiscard]] JournaldLimits read_journald(const platform::SystemRoots& roots);

/// One logrotate rule: the patterns before `{` and what applies to them (the file's defaults, then the block's).
struct RotateRule final {
    std::vector<std::string> patterns;
    std::string file;           ///< where it is
    std::string frequency;      ///< "hourly", "daily", "weekly", "monthly", "yearly"; empty: logrotate's own (weekly)
    std::uint64_t size{0U};     ///< `size`: rotated by size alone; 0 when not set
    std::uint64_t maxsize{0U};  ///< `maxsize`; 0 when not set
    std::uint32_t rotate{0U};   ///< copies kept (`rotate`); 0 when the rule keeps none
    bool compress{false};
};

/// logrotate's configuration.
struct RotateConfig final {
    bool installed{false};  ///< /etc/logrotate.conf exists
    std::vector<RotateRule> rules;
};

/// Parses one logrotate file: @p defaults are the directives outside blocks so far (updated by this file's), each
/// block becomes a rule in @p rules, and the targets of `include` lines are added to @p includes.
void parse_logrotate(std::string_view text, std::string_view file, RotateRule& defaults, std::vector<RotateRule>& rules,
                     std::vector<std::string>& includes);

/// Reads /etc/logrotate.conf and what it includes (files, and folders' files without logrotate's ignored endings),
/// below @p roots.
[[nodiscard]] RotateConfig read_logrotate(const platform::SystemRoots& roots);

/// @return the rule whose pattern matches @p path (fnmatch with FNM_PATHNAME), or nullptr.
[[nodiscard]] const RotateRule* rule_for(const RotateConfig& config, std::string_view path) noexcept;

/// @return the days a rule's period is (1 for hourly and daily, 7 for weekly and its default, 30, 365).
[[nodiscard]] std::uint64_t period_days(const RotateRule& rule) noexcept;

/// What to change, and why.
struct Advice final {
    std::string log;    ///< the log it is about
    std::string why;    ///< a sentence
    std::string file;   ///< the file to make or change; empty when the advice is a command
    std::string lines;  ///< the lines to put there (or the command), one per line
    std::string note;   ///< what to do next, or what to know
};

/// The journal's limit as journald applies it.
struct JournalLimit final {
    std::uint64_t bytes{0U};  ///< the limit; 0 when unknown (no file system size)
    bool by_default{true};    ///< not set: 10% of the file system, at most kJournalDefaultCap
};

/// @return the limit @p limits give on a file system of @p fs_bytes.
[[nodiscard]] JournalLimit journal_limit(const JournaldLimits& limits, std::uint64_t fs_bytes) noexcept;

/// @return a SystemMaxUse that keeps kJournalDaysWanted days at @p per_day: a multiple of 256 MiB, at least 256 MiB,
///         at most @p cap (when not 0).
[[nodiscard]] std::uint64_t suggested_journal_size(std::uint64_t per_day, std::uint64_t cap) noexcept;

/// @return a `maxsize` for a log growing @p per_day: a multiple of 64 MiB, at least 64 MiB, at most 1 GiB.
[[nodiscard]] std::uint64_t suggested_maxsize(std::uint64_t per_day) noexcept;

/// @return the advice for @p logs (rates decided) under @p journald, @p rotate, with the journal's file system of
///         @p journal_fs_bytes (0 when unknown).
[[nodiscard]] std::vector<Advice> advise(const std::vector<Log>& logs, const JournaldLimits& journald,
                                         const RotateConfig& rotate, std::uint64_t journal_fs_bytes);

/// What `housewerk log-growth` reports.
struct Report final {
    std::vector<Log> logs;  ///< fastest first; then the largest
    std::size_t unreadable{0U};
    bool truncated{false};
    bool root{false};
    JournaldLimits journald;
    JournalLimit journal_limit;
    RotateConfig rotate;
    std::vector<Advice> advice;
    std::uint64_t total_bytes{0U};
    std::uint64_t total_per_day{0U};  ///< of the logs with a rate
    std::string samples_file;         ///< where the samples are kept; empty when there is no place
    bool samples_saved{false};
    std::size_t samples_runs{0U};  ///< the most samples any log has, this run's included
};

/// How to run the check.
struct CheckOptions final {
    platform::SystemRoots roots;
    bool root{false};
    std::int64_t now{0};
    std::string samples_file;  ///< empty: no samples are read or kept
};

/// Finds the logs, reads and updates the samples, decides each rate, reads the limits and advises.
[[nodiscard]] Report check(const CheckOptions& options);

}  // namespace house::loggrowth

#endif  // HOUSE_FEATURES_LOG_GROWTH_LOG_LIMITS_HPP
