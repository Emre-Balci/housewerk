#include "features/log_growth/log_growth.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <utility>

#include "platform/fs_birth.hpp"
#include "platform/fs_tree.hpp"

namespace house::loggrowth {

namespace {

constexpr std::string_view kSamplesHeader{"# housewerk log sizes 1"};
constexpr std::array<std::string_view, 8U> kCompressed{".gz", ".xz", ".bz2", ".zst", ".lz4", ".lzma", ".lzo", ".Z"};
constexpr std::array<std::string_view, 2U> kJournalRoots{"/var/log/journal", "/run/log/journal"};
constexpr std::string_view kLogRoot{"/var/log"};
/// Files kept from one walk, before grouping: every log with several rotated copies.
constexpr std::size_t kMaxFiles{kMaxLogs * 16U};
constexpr std::size_t kMachineIdLength{32U};
constexpr std::size_t kRealtimeLength{16U};
constexpr std::int64_t kMicroseconds{1000000};

[[nodiscard]] bool ends_with(const std::string_view text, const std::string_view suffix) noexcept {
    return (text.size() >= suffix.size()) && (text.substr(text.size() - suffix.size()) == suffix);
}

[[nodiscard]] bool all_digits(const std::string_view text) noexcept {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](const char c) { return (c >= '0') && (c <= '9'); });
}

[[nodiscard]] bool all_hex(const std::string_view text) noexcept {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](const char c) {
        return ((c >= '0') && (c <= '9')) || ((c >= 'a') && (c <= 'f'));
    });
}

/// @return @p text without a date suffix ("-20261201", "-2026120113", "-2026-12-01"); empty when it has none.
[[nodiscard]] std::string_view without_date(const std::string_view text) noexcept {
    constexpr std::size_t kDashedDate{11U};  // "-2026-12-01"
    const std::size_t dash{text.rfind('-')};
    if ((dash != std::string_view::npos) && (dash > 0U)) {
        const std::string_view digits{text.substr(dash + 1U)};
        if (all_digits(digits) && ((digits.size() == 8U) || (digits.size() == 10U))) {
            return text.substr(0U, dash);
        }
    }
    if (text.size() > kDashedDate) {
        const std::string_view date{text.substr(text.size() - kDashedDate)};
        if ((date[0] == '-') && (date[5] == '-') && (date[8] == '-') && all_digits(date.substr(1U, 4U)) &&
            all_digits(date.substr(6U, 2U)) && all_digits(date.substr(9U, 2U))) {
            return text.substr(0U, text.size() - kDashedDate);
        }
    }
    return std::string_view{};
}

template <typename T>
[[nodiscard]] bool parse_number(const std::string_view text, T& value) noexcept {
    if (text.empty()) {
        return false;
    }
    const char* const begin{text.data()};
    const char* const end{begin + text.size()};
    const std::from_chars_result result{std::from_chars(begin, end, value)};
    return (result.ec == std::errc{}) && (result.ptr == end);
}

/// A regular file the walk met.
struct WalkedFile final {
    std::string folder;  ///< the system's path of its folder
    std::string name;
    std::uint64_t bytes{0U};
    std::uint64_t inode{0U};
    std::int64_t mtime{0};
};

/// Keeps the regular files of a walk with their folders' system paths.
class FileCollector final : public platform::TreeVisitor {
public:
    FileCollector(std::string root, std::vector<WalkedFile>& files) noexcept : root_{std::move(root)}, files_{files} {}

    void enter_folder(const platform::TreeEntry& folder, const std::size_t depth) override {
        if ((depth == 0U) || folders_.empty()) {
            folders_.push_back(root_);
        } else {
            std::string path{folders_.back()};
            path += '/';
            path += folder.name;
            folders_.push_back(std::move(path));
        }
    }

    void leave_folder(const bool readable) override {
        if (!readable) {
            ++unreadable_;
        }
        if (!folders_.empty()) {
            folders_.pop_back();
        }
    }

    void file(const platform::TreeEntry& entry) override {
        if ((entry.kind != platform::EntryKind::kFile) || folders_.empty()) {
            return;
        }
        if (files_.size() >= kMaxFiles) {
            truncated_ = true;
            return;
        }
        WalkedFile walked{};
        walked.folder = folders_.back();
        walked.name = std::string{entry.name};
        walked.bytes = entry.bytes;
        walked.inode = entry.inode;
        walked.mtime = entry.mtime;
        files_.push_back(std::move(walked));
    }

    void not_entered(const platform::TreeEntry& /*folder*/, const platform::NotEntered /*reason*/) override {}

    [[nodiscard]] std::size_t unreadable() const noexcept {
        return unreadable_;
    }
    [[nodiscard]] bool truncated() const noexcept {
        return truncated_;
    }

private:
    std::string root_;
    std::vector<WalkedFile>& files_;
    std::vector<std::string> folders_;
    std::size_t unreadable_{0U};
    bool truncated_{false};
};

/// @return the journal folder (a machine id's folder under one of kJournalRoots) that @p folder is, or empty.
[[nodiscard]] std::string_view journal_folder_of(const std::string_view folder) noexcept {
    for (const std::string_view root : kJournalRoots) {
        if ((folder.size() > (root.size() + 1U)) && (folder.substr(0U, root.size()) == root) &&
            (folder[root.size()] == '/') && (folder.find('/', root.size() + 1U) == std::string_view::npos)) {
            return folder;
        }
    }
    return std::string_view{};
}

[[nodiscard]] bool in_journal_root(const std::string_view folder) noexcept {
    return std::any_of(kJournalRoots.begin(), kJournalRoots.end(), [folder](const std::string_view root) {
        return (folder == root) || ((folder.size() > root.size()) && (folder.substr(0U, root.size()) == root) &&
                                    (folder[root.size()] == '/'));
    });
}

void add_journal_file(Log& log, const WalkedFile& file, const platform::SystemRoots& roots) {
    if (!ends_with(file.name, ".journal") && !ends_with(file.name, ".journal~")) {
        return;
    }
    log.journal = true;
    log.current = true;
    log.bytes += file.bytes;
    const std::int64_t head{journal_head_time(file.name)};
    if (head > 0) {
        ++log.rotated;
        log.oldest_entry = (log.oldest_entry == 0) ? head : std::min(log.oldest_entry, head);
    } else {
        const takt::Result<std::int64_t> birth{platform::birth_time(roots.path(file.folder + "/" + file.name))};
        if (birth.has_value() && (birth.value() > 0)) {
            log.birth = (log.birth == 0) ? birth.value() : std::min(log.birth, birth.value());
        }
    }
}

void add_log_file(Log& log, const WalkedFile& file, const bool rotated, const platform::SystemRoots& roots) {
    if (rotated) {
        ++log.rotated;
        log.rotated_bytes += file.bytes;
        log.newest_rotation = std::max(log.newest_rotation, file.mtime);
        return;
    }
    log.current = true;
    log.bytes = file.bytes;
    log.inode = file.inode;
    const takt::Result<std::int64_t> birth{platform::birth_time(roots.path(log.path))};
    log.birth = (birth.has_value() && (birth.value() > 0)) ? birth.value() : 0;
}

/// Groups @p files into @p found's logs.
void group(const std::vector<WalkedFile>& files, const platform::SystemRoots& roots, Found& found) {
    std::map<std::string, Log> logs{};
    for (const WalkedFile& file : files) {
        const std::string_view journal{journal_folder_of(file.folder)};
        std::string key{};
        std::string base{};
        if (!journal.empty()) {
            key = std::string{journal};
        } else if (in_journal_root(file.folder)) {
            continue;
        } else {
            base = rotated_base(file.name);
            key = file.folder + "/" + (base.empty() ? file.name : base);
        }
        auto place{logs.find(key)};
        if (place == logs.end()) {
            if (logs.size() >= kMaxLogs) {
                found.truncated = true;
                continue;
            }
            Log log{};
            log.path = key;
            place = logs.emplace(key, std::move(log)).first;
        }
        if (!journal.empty()) {
            add_journal_file(place->second, file, roots);
        } else {
            add_log_file(place->second, file, !base.empty(), roots);
        }
    }
    found.logs.reserve(logs.size());
    for (auto& entry : logs) {
        found.logs.push_back(std::move(entry.second));
    }
}

}  // namespace

std::string rotated_base(const std::string_view name) {
    std::string_view rest{name};
    bool compressed{false};
    for (const std::string_view suffix : kCompressed) {
        if (!compressed && (rest.size() > suffix.size()) && ends_with(rest, suffix)) {
            rest.remove_suffix(suffix.size());
            compressed = true;
        }
    }
    std::string_view base{};
    const std::size_t dot{rest.rfind('.')};
    if (ends_with(rest, ".old")) {
        base = rest.substr(0U, rest.size() - 4U);
    } else if ((dot != std::string_view::npos) && all_digits(rest.substr(dot + 1U)) && (rest.size() - dot - 1U) <= 6U) {
        base = rest.substr(0U, dot);
    } else {
        base = without_date(rest);
    }
    if (base.empty() && compressed) {
        base = rest;
    }
    return std::string{base};
}

std::int64_t journal_head_time(const std::string_view name) noexcept {
    std::string_view rest{name};
    if (!ends_with(rest, ".journal")) {
        return 0;
    }
    rest.remove_suffix(8U);
    const std::size_t at{rest.find('@')};
    if (at == std::string_view::npos) {
        return 0;
    }
    rest = rest.substr(at + 1U);
    const std::size_t first{rest.find('-')};
    const std::size_t last{rest.rfind('-')};
    if ((first != kMachineIdLength) || (last == first) || !all_hex(rest.substr(0U, first)) ||
        !all_hex(rest.substr(first + 1U, last - first - 1U))) {
        return 0;
    }
    const std::string_view realtime{rest.substr(last + 1U)};
    std::uint64_t microseconds{0U};
    if ((realtime.size() != kRealtimeLength) || !all_hex(realtime)) {
        return 0;
    }
    const char* const begin{realtime.data()};
    const char* const end{begin + realtime.size()};
    const std::from_chars_result result{std::from_chars(begin, end, microseconds, 16)};
    if ((result.ec != std::errc{}) || (result.ptr != end)) {
        return 0;
    }
    const std::uint64_t seconds{microseconds / static_cast<std::uint64_t>(kMicroseconds)};
    return (seconds > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
               ? 0
               : static_cast<std::int64_t>(seconds);
}

std::uint64_t per_day(const std::uint64_t bytes, const std::int64_t span) noexcept {
    if (span <= 0) {
        return 0U;
    }
    const std::uint64_t seconds{static_cast<std::uint64_t>(span)};
    const std::uint64_t day{static_cast<std::uint64_t>(kDaySeconds)};
    const std::uint64_t whole{bytes / seconds};
    if (whole > (std::numeric_limits<std::uint64_t>::max() / day) - day) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return (whole * day) + (((bytes % seconds) * day) / seconds);
}

Samples parse_samples(const std::string_view text) {
    Samples samples{};
    std::size_t start{0U};
    bool header{false};
    // Each pass consumes one line: at most text.size() + 1 passes.
    for (std::size_t pass{0U}; (start <= text.size()) && (pass <= text.size()); ++pass) {
        std::size_t end{text.find('\n', start)};
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view line{text.substr(start, end - start)};
        start = end + 1U;
        if (!header) {
            header = (line == kSamplesHeader);
            if (!header) {
                break;
            }
            continue;
        }
        std::array<std::string_view, 4U> fields{};
        std::size_t from{0U};
        std::size_t count{0U};
        for (; (count < fields.size()) && (from <= line.size()); ++count) {
            const std::size_t tab{line.find('\t', from)};
            const std::size_t stop{(tab == std::string_view::npos) ? line.size() : tab};
            fields[count] = line.substr(from, stop - from);
            from = stop + 1U;
        }
        Sample sample{};
        if ((count == fields.size()) && (from > line.size()) && !fields[0].empty() && (fields[0].front() == '/') &&
            parse_number(fields[1], sample.time) && parse_number(fields[2], sample.bytes) &&
            parse_number(fields[3], sample.inode)) {
            samples[std::string{fields[0]}].push_back(sample);
        }
    }
    for (auto& entry : samples) {
        std::stable_sort(entry.second.begin(), entry.second.end(),
                         [](const Sample& left, const Sample& right) { return left.time < right.time; });
    }
    return samples;
}

std::string format_samples(const Samples& samples) {
    std::string text{kSamplesHeader};
    text += '\n';
    for (const auto& entry : samples) {
        if (entry.first.find_first_of("\t\n") != std::string::npos) {
            continue;
        }
        for (const Sample& sample : entry.second) {
            text += entry.first;
            text += '\t';
            text += std::to_string(sample.time);
            text += '\t';
            text += std::to_string(sample.bytes);
            text += '\t';
            text += std::to_string(sample.inode);
            text += '\n';
        }
    }
    return text;
}

void add_samples(Samples& samples, const std::vector<Log>& logs, const std::int64_t now) {
    Samples kept{};
    for (const Log& log : logs) {
        if (log.journal || !log.current) {
            continue;
        }
        std::vector<Sample> list{};
        const auto old{samples.find(log.path)};
        if (old != samples.end()) {
            for (const Sample& sample : old->second) {
                if ((sample.time <= now) && ((now - sample.time) <= kSampleMaxAge)) {
                    list.push_back(sample);
                }
            }
        }
        const Sample sample{now, log.bytes, log.inode};
        const std::size_t size{list.size()};
        if ((size >= 2U) && ((list[size - 1U].time - list[size - 2U].time) < kSampleSpacing)) {
            list.back() = sample;
        } else {
            list.push_back(sample);
        }
        if (list.size() > kMaxSamplesPerLog) {
            list.erase(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(list.size() - kMaxSamplesPerLog));
        }
        kept.emplace(log.path, std::move(list));
    }
    samples = std::move(kept);
}

Measured measure(const std::vector<Sample>& samples) noexcept {
    Measured measured{};
    if (samples.size() < 2U) {
        return measured;
    }
    for (std::size_t index{1U}; index < samples.size(); ++index) {
        const Sample& before{samples[index - 1U]};
        const Sample& after{samples[index]};
        const bool same_file{(after.inode == before.inode) && (after.bytes >= before.bytes)};
        measured.grown += same_file ? (after.bytes - before.bytes) : after.bytes;
    }
    measured.span = samples.back().time - samples.front().time;
    return measured;
}

void decide_rate(Log& log, const std::vector<Sample>* const samples, const std::int64_t now) noexcept {
    log.source = Source::kNone;
    log.per_day = 0U;
    log.span = 0;
    Source estimate{Source::kNone};
    std::int64_t start{0};
    if (log.journal) {
        start = (log.oldest_entry > 0) ? log.oldest_entry : log.birth;
        estimate = (start > 0) ? Source::kJournal : Source::kNone;
    } else if (log.current && ((log.newest_rotation > 0) || (log.birth > 0))) {
        start = std::max(log.newest_rotation, log.birth);
        estimate = (start == log.newest_rotation) ? Source::kRotation : Source::kBirth;
    } else {
        estimate = Source::kNone;
    }
    const std::int64_t estimate_span{now - start};
    if ((estimate != Source::kNone) && (estimate_span < kMinSpan)) {
        estimate = Source::kNone;
    }
    Measured measured{};
    if ((samples != nullptr) && !log.journal) {
        measured = measure(*samples);
    }
    const bool measured_enough{measured.span >= kMinSpan};
    if (measured_enough && ((measured.span >= kSamplesPreferredSpan) || (estimate == Source::kNone))) {
        log.source = Source::kSamples;
        log.span = measured.span;
        log.per_day = per_day(measured.grown, measured.span);
    } else if (estimate != Source::kNone) {
        log.source = estimate;
        log.span = estimate_span;
        log.per_day = per_day(log.bytes, estimate_span);
    } else {
        log.source = Source::kNone;
    }
}

Found find_logs(const platform::SystemRoots& roots) {
    Found found{};
    std::vector<WalkedFile> files{};
    const std::array<std::string_view, 2U> walked{kLogRoot, kJournalRoots[1]};
    platform::TreeWalkOptions options{};
    options.max_depth = kMaxDepth;
    for (const std::string_view root : walked) {
        FileCollector collector{std::string{root}, files};
        platform::TreeWalkStats stats{};
        const takt::Status status{platform::walk_tree(roots.path(root), options, collector, stats)};
        if ((status != takt::Status::kOk) && (status != takt::Status::kNotFound)) {
            ++found.unreadable;
        }
        found.unreadable += collector.unreadable();
        found.truncated = found.truncated || collector.truncated();
    }
    group(files, roots, found);
    return found;
}

}  // namespace house::loggrowth
