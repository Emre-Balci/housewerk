/// @file log_growth.hpp
/// @brief Which logs grow fastest (docs/FEATURES.md, 9, item 7): the files of /var/log, grouped with their rotated
///        copies, and the journal's folders, each with how much it grows a day and how that was found.
///
/// A rate comes from what the files say, at once: the bytes written since the last rotation (the newest rotated
/// copy's time, or the file's birth time where statx gives it), or, for the journal, the bytes kept over the time
/// its archived files cover (their names hold their first entry's time). Each run also keeps the sizes it saw
/// (samples, in Housewerk's state folder); once they cover a day, the rate is what was measured between them.
/// It only reads, apart from that samples file. Without root, the logs this account cannot read are counted.

#ifndef HOUSE_FEATURES_LOG_GROWTH_LOG_GROWTH_HPP
#define HOUSE_FEATURES_LOG_GROWTH_LOG_GROWTH_HPP

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "platform/system_roots.hpp"

namespace house::loggrowth {

inline constexpr std::int64_t kDaySeconds{86400};
/// A rate needs at least this span: less says more about the moment than about the log.
inline constexpr std::int64_t kMinSpan{3600};
/// Samples are preferred to the estimate once they cover this.
inline constexpr std::int64_t kSamplesPreferredSpan{kDaySeconds};
/// Samples closer than this to the last one replace it, so frequent runs do not push old samples out.
inline constexpr std::int64_t kSampleSpacing{3600};
/// Samples older than this are dropped.
inline constexpr std::int64_t kSampleMaxAge{90 * kDaySeconds};
inline constexpr std::size_t kMaxSamplesPerLog{32U};
/// Logs (current files with their rotated copies, and journal folders) kept from one walk.
inline constexpr std::size_t kMaxLogs{8192U};
/// Folders below /var/log that are entered.
inline constexpr std::uint32_t kMaxDepth{4U};
inline constexpr std::size_t kDefaultTop{10U};
inline constexpr std::size_t kMaxTop{500U};
/// The largest samples file read.
inline constexpr std::size_t kMaxSamplesFileBytes{std::size_t{8U} << 20U};

/// Where a rate comes from.
enum class Source : std::uint8_t {
    kNone,      ///< no rate: nothing tells when the bytes were written, or too short a span
    kRotation,  ///< the current file's bytes since the newest rotated copy was made
    kBirth,     ///< the current file's bytes since the file was made
    kJournal,   ///< the journal's bytes over the time its files cover
    kSamples,   ///< measured between this run's samples
};

/// One log: a current file and its rotated copies, or one journal folder.
struct Log final {
    std::string path;  ///< the current file ("/var/log/syslog"), or the journal folder; as on the system
    bool journal{false};
    bool current{false};      ///< the current file exists (a log can be only rotated copies)
    std::uint64_t bytes{0U};  ///< space of the current file; of every file for a journal
    std::uint64_t inode{0U};  ///< the current file's
    std::uint64_t rotated_bytes{0U};
    std::size_t rotated{0U};          ///< rotated copies; archived files for a journal
    std::int64_t newest_rotation{0};  ///< the newest rotated copy's modification time; 0 without one
    std::int64_t birth{0};            ///< the current file's birth time; 0 when unknown
    std::int64_t oldest_entry{0};     ///< journal: the first entry of its oldest archived file; 0 when unknown

    // Decided by decide_rate():
    Source source{Source::kNone};
    std::uint64_t per_day{0U};  ///< bytes a day
    std::int64_t span{0};       ///< seconds the rate is over

    [[nodiscard]] std::uint64_t total_bytes() const noexcept {
        return bytes + rotated_bytes;
    }
};

/// @return the current file's name for a rotated copy's @p name ("syslog.2.gz" -> "syslog", "dpkg.log-20261201" ->
///         "dpkg.log", "Xorg.0.log.old" -> "Xorg.0.log"); empty when @p name is not a rotated copy's.
[[nodiscard]] std::string rotated_base(std::string_view name);

/// @return the time (seconds) of the first entry of an archived journal file named @p name
///         ("system@<id>-<seqnum>-<realtime>.journal", the realtime in microseconds as 16 hex digits); 0 when the
///         name is not an archived file's.
[[nodiscard]] std::int64_t journal_head_time(std::string_view name) noexcept;

/// @return @p bytes over @p span seconds, as bytes a day; 0 when @p span is not positive.
[[nodiscard]] std::uint64_t per_day(std::uint64_t bytes, std::int64_t span) noexcept;

/// One run's view of one log, as kept in the samples file.
struct Sample final {
    std::int64_t time{0};
    std::uint64_t bytes{0U};
    std::uint64_t inode{0U};
};

/// Every log's samples, by path.
using Samples = std::map<std::string, std::vector<Sample>>;

/// @return the samples in @p text (the samples file); lines that cannot be read are left out.
[[nodiscard]] Samples parse_samples(std::string_view text);
/// @return the text of the samples file for @p samples.
[[nodiscard]] std::string format_samples(const Samples& samples);

/// Adds this run's sample of every file log in @p logs at @p now (a sample closer than kSampleSpacing to the last
/// one replaces it), drops samples older than kSampleMaxAge and logs not in @p logs, and keeps the newest
/// kMaxSamplesPerLog of each.
void add_samples(Samples& samples, const std::vector<Log>& logs, std::int64_t now);

/// The growth measured by @p samples (oldest first): the bytes each step added, a new inode or a smaller size
/// counting as a rotation (the new size is what was written since).
struct Measured final {
    std::uint64_t grown{0U};
    std::int64_t span{0};
};
[[nodiscard]] Measured measure(const std::vector<Sample>& samples) noexcept;

/// Sets @p log's source, per_day and span at @p now: the samples when they cover kSamplesPreferredSpan (or when
/// nothing else gives a rate and they cover kMinSpan), else the journal's span, the time since the newest
/// rotation or since the file's birth, whichever is later. @p samples: the log's samples, or nullptr.
void decide_rate(Log& log, const std::vector<Sample>* samples, std::int64_t now) noexcept;

/// What was found under the system's log folders.
struct Found final {
    std::vector<Log> logs;
    std::size_t unreadable{0U};  ///< folders or files this account could not read
    bool truncated{false};       ///< more than kMaxLogs logs: the rest were left out
};

/// Walks /var/log (kMaxDepth folders deep, no link followed, no other file system entered; the journal's folders
/// left to the journal) and reads the journal folders of /var/log/journal and /run/log/journal, below @p roots.
/// Paths in the result are the system's, without @p roots.prefix.
[[nodiscard]] Found find_logs(const platform::SystemRoots& roots);

}  // namespace house::loggrowth

#endif  // HOUSE_FEATURES_LOG_GROWTH_LOG_GROWTH_HPP
