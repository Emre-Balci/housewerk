#include "features/log_growth/log_limits.hpp"

#include <fnmatch.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <map>
#include <set>
#include <utility>

#include "core/format.hpp"
#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "platform/fs_list.hpp"
#include "platform/mounts.hpp"

namespace house::loggrowth {

using core::fill;
using core::format_bytes;
using core::tr;

namespace {

constexpr std::size_t kMaxConfigBytes{std::size_t{1U} << 20U};
constexpr std::size_t kMaxFolderEntries{4096U};
/// logrotate files read, includes and all.
constexpr std::size_t kMaxRotateFiles{1024U};
constexpr std::size_t kMaxAdvice{20U};
constexpr std::uint64_t kJournalStep{256U * kMiB};
constexpr std::uint64_t kMaxsizeStep{64U * kMiB};
constexpr std::uint64_t kMaxsizeCap{kGiB};
/// A default journal limit this much larger than the suggestion is worth lowering.
constexpr std::uint64_t kJournalSaving{512U * kMiB};
constexpr std::string_view kJournalDropIn{"/etc/systemd/journald.conf.d/size.conf"};
constexpr std::string_view kPersistentJournal{"/var/log/journal/"};

/// Endings of files logrotate does not read in an included folder (its default `tabooext`), and editors' copies.
constexpr std::array<std::string_view, 18U> kTaboo{
    "~",       ".bak",     ".cfsaved", ".disabled", ".dpkg-bak", ".dpkg-del", ".dpkg-dist", ".dpkg-new", ".dpkg-old",
    ".rpmnew", ".rpmorig", ".rpmsave", ".swp",      ".ucf-dist", ".ucf-new",  ".ucf-old",   ",v",        ".save"};
/// Files that are not text logs and that logrotate does not keep small (fixed records per user).
constexpr std::array<std::string_view, 3U> kRecordFiles{"lastlog", "faillog", "tallylog"};

[[nodiscard]] bool ends_with(const std::string_view text, const std::string_view suffix) noexcept {
    return (text.size() >= suffix.size()) && (text.substr(text.size() - suffix.size()) == suffix);
}

[[nodiscard]] bool is_space(const char c) noexcept {
    return (c == ' ') || (c == '\t') || (c == '\r');
}

[[nodiscard]] std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1U);
    }
    return text;
}

[[nodiscard]] char lower(const char c) noexcept {
    return ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
}

/// @return the lines of @p text, each trimmed.
[[nodiscard]] std::vector<std::string_view> lines_of(const std::string_view text) {
    std::vector<std::string_view> lines{};
    std::size_t start{0U};
    // Each pass takes one line: at most text.size() + 1 passes.
    for (std::size_t pass{0U}; (start <= text.size()) && (pass <= text.size()); ++pass) {
        std::size_t end{text.find('\n', start)};
        if (end == std::string_view::npos) {
            end = text.size();
        }
        lines.push_back(trim(text.substr(start, end - start)));
        start = end + 1U;
    }
    return lines;
}

/// @return the words of @p text split at spaces, quotes removed.
[[nodiscard]] std::vector<std::string> words_of(const std::string_view text) {
    std::vector<std::string> words{};
    std::string word{};
    bool quoted{false};
    for (const char c : text) {
        if ((c == '"') || (c == '\'')) {
            quoted = !quoted;
        } else if (is_space(c) && !quoted) {
            if (!word.empty()) {
                words.push_back(std::move(word));
                word.clear();
            }
        } else {
            word += c;
        }
    }
    if (!word.empty()) {
        words.push_back(std::move(word));
    }
    return words;
}

[[nodiscard]] std::uint64_t round_up(const std::uint64_t value, const std::uint64_t step) noexcept {
    const std::uint64_t steps{(value / step) + (((value % step) != 0U) ? 1U : 0U)};
    return (steps > (std::numeric_limits<std::uint64_t>::max() / step)) ? std::numeric_limits<std::uint64_t>::max()
                                                                        : steps * step;
}

[[nodiscard]] std::uint64_t saturating_multiply(const std::uint64_t value, const std::uint64_t factor) noexcept {
    return ((factor != 0U) && (value > (std::numeric_limits<std::uint64_t>::max() / factor)))
               ? std::numeric_limits<std::uint64_t>::max()
               : value * factor;
}

/// @return @p bytes as journald and logrotate write sizes: "2G", "512M".
[[nodiscard]] std::string size_setting(const std::uint64_t bytes) {
    if ((bytes >= kGiB) && ((bytes % kGiB) == 0U)) {
        return std::to_string(bytes / kGiB) + "G";
    }
    return std::to_string(round_up(bytes, kMiB) / kMiB) + "M";
}

[[nodiscard]] std::string base_name(const std::string_view path) {
    const std::size_t slash{path.rfind('/')};
    return std::string{(slash == std::string_view::npos) ? path : path.substr(slash + 1U)};
}

/// @return @p name made safe as a file name in /etc/logrotate.d: letters, digits, '.', '-' and '_' only.
[[nodiscard]] std::string rule_file_name(const std::string_view name) {
    std::string safe{};
    for (const char c : name) {
        const bool plain{((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) ||
                         (c == '.') || (c == '-') || (c == '_')};
        safe += plain ? c : '_';
    }
    if (safe.empty() || (safe.front() == '.')) {
        safe.insert(0U, "log");
    }
    return safe;
}

void apply_rotate_directive(const std::string_view line, RotateRule& rule) {
    std::vector<std::string> words{words_of(line)};
    if (words.empty()) {
        return;
    }
    // "size=100k" is an older spelling of "size 100k".
    const std::size_t equals{words[0].find('=')};
    if (equals != std::string::npos) {
        words.insert(words.begin() + 1, words[0].substr(equals + 1U));
        words[0].resize(equals);
    }
    const std::string& name{words[0]};
    const std::string value{(words.size() > 1U) ? words[1] : std::string{}};
    std::uint64_t number{0U};
    if ((name == "hourly") || (name == "daily") || (name == "weekly") || (name == "monthly") || (name == "yearly")) {
        rule.frequency = name;
    } else if (name == "rotate") {
        std::int64_t count{0};
        const char* const end{value.data() + value.size()};
        const std::from_chars_result result{std::from_chars(value.data(), end, count)};
        if ((result.ec == std::errc{}) && (result.ptr == end)) {
            rule.rotate = (count < 0) ? std::numeric_limits<std::uint32_t>::max()
                                      : static_cast<std::uint32_t>(std::min<std::int64_t>(count, 1000000));
        }
    } else if ((name == "size") && parse_size(value, number)) {
        rule.size = number;
    } else if ((name == "maxsize") && parse_size(value, number)) {
        rule.maxsize = number;
    } else if (name == "compress") {
        rule.compress = true;
    } else if (name == "nocompress") {
        rule.compress = false;
    } else {
        // Other directives do not change how large a log gets.
    }
}

[[nodiscard]] bool is_script_start(const std::string_view line) noexcept {
    const std::string_view word{line.substr(0U, line.find_first_of(" \t"))};
    return (word == "postrotate") || (word == "prerotate") || (word == "firstaction") || (word == "lastaction") ||
           (word == "preremove");
}

[[nodiscard]] bool is_taboo(const std::string_view name) noexcept {
    return name.empty() || (name.front() == '.') ||
           std::any_of(kTaboo.begin(), kTaboo.end(),
                       [name](const std::string_view end) { return ends_with(name, end); });
}

/// Adds the files @p include names (a file, or a folder's files in name order) to @p queue.
void queue_include(const platform::SystemRoots& roots, const std::string& include, std::vector<std::string>& queue) {
    std::vector<platform::FolderEntry> entries{};
    const takt::Status listed{platform::list_folder(roots.path(include), kMaxFolderEntries, entries)};
    if ((listed != takt::Status::kOk) && (listed != takt::Status::kResourceLimit)) {
        queue.push_back(include);
        return;
    }
    std::vector<std::string> names{};
    for (const platform::FolderEntry& entry : entries) {
        if ((entry.kind == platform::EntryKind::kFile) && !is_taboo(entry.name)) {
            names.push_back(entry.name);
        }
    }
    std::sort(names.begin(), names.end());
    for (const std::string& name : names) {
        std::string path{include};
        path += '/';
        path += name;
        queue.push_back(std::move(path));
    }
}

[[nodiscard]] std::size_t leading_digits(const std::string_view text) noexcept {
    std::size_t count{0U};
    while ((count < text.size()) && (text[count] >= '0') && (text[count] <= '9')) {
        ++count;
    }
    return count;
}

[[nodiscard]] std::size_t leading_letters(const std::string_view text) noexcept {
    std::size_t count{0U};
    while ((count < text.size()) &&
           (((text[count] >= 'a') && (text[count] <= 'z')) || ((text[count] >= 'A') && (text[count] <= 'Z')))) {
        ++count;
    }
    return count;
}

/// @return the seconds of the systemd time unit @p name ("" is seconds); 0 when it is not one.
[[nodiscard]] std::int64_t unit_seconds(const std::string_view name) noexcept {
    struct Unit final {
        std::string_view name;
        std::int64_t seconds;
    };
    static constexpr std::array<Unit, 25U> kUnits{{{"", 1},
                                                   {"seconds", 1},
                                                   {"second", 1},
                                                   {"sec", 1},
                                                   {"s", 1},
                                                   {"minutes", 60},
                                                   {"minute", 60},
                                                   {"min", 60},
                                                   {"m", 60},
                                                   {"hours", 3600},
                                                   {"hour", 3600},
                                                   {"hr", 3600},
                                                   {"h", 3600},
                                                   {"days", 86400},
                                                   {"day", 86400},
                                                   {"d", 86400},
                                                   {"weeks", 604800},
                                                   {"week", 604800},
                                                   {"w", 604800},
                                                   {"months", 2629800},
                                                   {"month", 2629800},
                                                   {"M", 2629800},
                                                   {"years", 31557600},
                                                   {"year", 31557600},
                                                   {"y", 31557600}}};
    const auto* const found{
        std::find_if(kUnits.begin(), kUnits.end(), [name](const Unit& unit) { return unit.name == name; })};
    return (found == kUnits.end()) ? 0 : found->seconds;
}

void apply_journald_setting(const std::string_view key, const std::string_view value, const std::string_view file,
                            JournaldLimits& limits) {
    std::uint64_t bytes{0U};
    std::int64_t seconds{0};
    if (key == "SystemMaxUse") {
        // An empty value resets the setting to journald's default.
        limits.max_use_set = !value.empty() && parse_size(value, bytes);
        limits.max_use = limits.max_use_set ? bytes : 0U;
        limits.max_use_file = limits.max_use_set ? std::string{file} : std::string{};
    } else if (key == "MaxRetentionSec") {
        limits.max_retention = (!value.empty() && parse_timespan(value, seconds)) ? seconds : 0;
    } else if (key == "Storage") {
        limits.storage = value.empty() ? std::string{"auto"} : std::string{value};
    } else {
        // Other settings do not bound the journal's size.
    }
}

void append_words(const std::string_view text, std::vector<std::string>& words) {
    for (std::string& word : words_of(text)) {
        words.push_back(std::move(word));
    }
}

void add_include(const std::string_view line, std::vector<std::string>& includes) {
    const std::vector<std::string> words{words_of(line)};
    if ((words.size() > 1U) && !words[1].empty() && (words[1].front() == '/')) {
        includes.push_back(words[1]);
    }
}

[[nodiscard]] std::string rate_text(const std::uint64_t per_day) {
    return fill(tr("{0} a day"), {format_bytes(per_day)});
}

void advise_journal(const Log& log, const JournaldLimits& journald, const std::uint64_t fs_bytes,
                    std::vector<Advice>& advice) {
    const bool persistent{log.path.compare(0U, kPersistentJournal.size(), kPersistentJournal) == 0};
    if (!persistent || (log.per_day == 0U) || (journald.storage == "volatile") || (journald.storage == "none")) {
        return;
    }
    const JournalLimit limit{journal_limit(journald, fs_bytes)};
    if (limit.bytes == 0U) {
        return;
    }
    const std::uint64_t days{limit.bytes / log.per_day};
    const std::uint64_t suggested{
        suggested_journal_size(log.per_day, limit.by_default ? limit.bytes : std::uint64_t{0U})};
    Advice item{};
    item.log = log.path;
    if (days < kJournalDaysShort) {
        item.why = fill(tr("The journal grows {0}, so its limit of {1} keeps only about {2} days."),
                        {rate_text(log.per_day), format_bytes(limit.bytes), std::to_string(days)});
        item.lines = "journalctl --since=-1d -o short | awk '{print $5}' | sort | uniq -c | sort -rn | head";
        item.note = std::string{tr("This lists what logged most in the last day: quiet it, or raise SystemMaxUse.")};
    } else if (limit.by_default && ((limit.bytes - std::min(limit.bytes, suggested)) >= kJournalSaving)) {
        item.why =
            fill(tr("The journal grows {0}; journald's default limit ({1}: 10% of the file system, at most 4 GiB) "
                    "keeps about {2} days. A limit of {3} keeps about {4} days and leaves the rest free."),
                 {rate_text(log.per_day), format_bytes(limit.bytes), std::to_string(days), format_bytes(suggested),
                  std::to_string(kJournalDaysWanted)});
        item.file = std::string{kJournalDropIn};
        item.lines = "[Journal]\nSystemMaxUse=" + size_setting(suggested);
        item.note = std::string{tr("Then: systemctl restart systemd-journald")};
    } else {
        return;
    }
    advice.push_back(std::move(item));
}

void advise_file(const Log& log, const RotateConfig& rotate, std::vector<Advice>& advice) {
    const std::string name{base_name(log.path)};
    if (!log.current || std::any_of(kRecordFiles.begin(), kRecordFiles.end(),
                                    [&name](const std::string_view record) { return name == record; })) {
        return;
    }
    const RotateRule* const rule{rule_for(rotate, log.path)};
    Advice item{};
    item.log = log.path;
    if (rule == nullptr) {
        if ((log.bytes < kUnrotatedBytes) && (log.per_day < kUnrotatedPerDay)) {
            return;
        }
        const std::string grows{(log.per_day > 0U) ? fill(tr(", grows {0}"), {rate_text(log.per_day)}) : std::string{}};
        if (!rotate.installed) {
            item.why = fill(tr("{0} is {1}{2}, and logrotate is not installed, so nothing rotates it."),
                            {log.path, format_bytes(log.bytes), grows});
            item.note = std::string{tr("Install logrotate (the package of that name), then add a rule for it.")};
        } else {
            item.why =
                fill(tr("{0} is {1}{2}, and no logrotate rule covers it."), {log.path, format_bytes(log.bytes), grows});
            item.file = "/etc/logrotate.d/" + rule_file_name(name);
            item.lines = "\"" + log.path + "\" {\n    weekly\n    rotate 4\n    maxsize " +
                         size_setting(suggested_maxsize(log.per_day)) +
                         "\n    compress\n    delaycompress\n    missingok\n    notifempty\n    copytruncate\n}";
            item.note = std::string{
                tr("copytruncate can lose the lines written while the file is copied: if the program reopens its log "
                   "on a signal, use create and a postrotate script that sends it instead.")};
        }
    } else {
        const std::uint64_t reaches{saturating_multiply(log.per_day, period_days(*rule))};
        if ((rule->size != 0U) || (rule->maxsize != 0U) || (reaches < kLargeRotation)) {
            return;
        }
        const std::string frequency{rule->frequency.empty() ? std::string{"weekly"} : rule->frequency};
        item.why = fill(tr("{0} grows {1}; rotated {2}, it reaches about {3} before each rotation."),
                        {log.path, rate_text(log.per_day), frequency, format_bytes(reaches)});
        item.file = rule->file;
        item.lines = "maxsize " + size_setting(suggested_maxsize(log.per_day));
        item.note = fill(tr("Add it to the rule for {0} in that file: logrotate then also rotates the log at its next "
                            "run (daily) once it is larger."),
                         {rule->patterns.empty() ? log.path : rule->patterns.front()});
    }
    advice.push_back(std::move(item));
}

}  // namespace

bool parse_size(const std::string_view text, std::uint64_t& bytes) noexcept {
    std::string_view rest{trim(text)};
    std::size_t digits{0U};
    while ((digits < rest.size()) && (rest[digits] >= '0') && (rest[digits] <= '9')) {
        ++digits;
    }
    if (digits == 0U) {
        return false;
    }
    std::uint64_t value{0U};
    const char* const begin{rest.data()};
    const char* const end{begin + digits};
    const std::from_chars_result result{std::from_chars(begin, end, value)};
    if ((result.ec != std::errc{}) || (result.ptr != end)) {
        return false;
    }
    rest.remove_prefix(digits);
    rest = trim(rest);
    if (!rest.empty() && (lower(rest.back()) == 'b')) {
        rest.remove_suffix(1U);
    }
    std::uint32_t shift{0U};
    if (rest.size() == 1U) {
        const char unit{lower(rest.front())};
        if (unit == 'k') {
            shift = 10U;
        } else if (unit == 'm') {
            shift = 20U;
        } else if (unit == 'g') {
            shift = 30U;
        } else if (unit == 't') {
            shift = 40U;
        } else {
            return false;
        }
    } else if (!rest.empty()) {
        return false;
    } else {
        shift = 0U;
    }
    if ((shift != 0U) && (value > (std::numeric_limits<std::uint64_t>::max() >> shift))) {
        return false;
    }
    bytes = value << shift;
    return true;
}

bool parse_timespan(const std::string_view text, std::int64_t& seconds) noexcept {
    std::string_view rest{trim(text)};
    std::int64_t total{0};
    bool any{false};
    // Each pass takes a number and its unit: at most text.size() passes.
    for (std::size_t pass{0U}; !rest.empty() && (pass < text.size()); ++pass) {
        const std::size_t digits{leading_digits(rest)};
        std::int64_t value{0};
        const char* const begin{rest.data()};
        const char* const end{begin + digits};
        const std::from_chars_result result{std::from_chars(begin, end, value)};
        if ((digits == 0U) || (result.ec != std::errc{}) || (result.ptr != end)) {
            return false;
        }
        rest = trim(rest.substr(digits));
        const std::size_t letters{leading_letters(rest)};
        const std::int64_t unit{unit_seconds(rest.substr(0U, letters))};
        if ((unit == 0) || (value > ((std::numeric_limits<std::int64_t>::max() - total) / unit))) {
            return false;
        }
        total += value * unit;
        any = true;
        rest = trim(rest.substr(letters));
    }
    if (!any) {
        return false;
    }
    seconds = total;
    return true;
}

void apply_journald(const std::string_view text, const std::string_view file, JournaldLimits& limits) {
    bool in_journal{false};
    for (const std::string_view line : lines_of(text)) {
        if (line.empty() || (line.front() == '#') || (line.front() == ';')) {
            continue;
        }
        if (line.front() == '[') {
            in_journal = (line == "[Journal]");
            continue;
        }
        const std::size_t equals{line.find('=')};
        if (!in_journal || (equals == std::string_view::npos)) {
            continue;
        }
        apply_journald_setting(trim(line.substr(0U, equals)), trim(line.substr(equals + 1U)), file, limits);
    }
}

JournaldLimits read_journald(const platform::SystemRoots& roots) {
    JournaldLimits limits{};
    std::string main_file{"/etc/systemd/journald.conf"};
    Expected<std::string> text{core::read_small_file(roots.path(main_file), kMaxConfigBytes)};
    if (!text.has_value()) {
        main_file = "/usr/lib/systemd/journald.conf";
        text = core::read_small_file(roots.path(main_file), kMaxConfigBytes);
    }
    if (text.has_value()) {
        apply_journald(text.value(), main_file, limits);
    }
    // Later folders hide the same name in earlier ones: /etc over /run over /usr/lib. A link (to /dev/null) masks.
    constexpr std::array<std::string_view, 3U> kDropIns{"/usr/lib/systemd/journald.conf.d",
                                                        "/run/systemd/journald.conf.d", "/etc/systemd/journald.conf.d"};
    std::map<std::string, std::string> files{};
    for (const std::string_view folder : kDropIns) {
        std::vector<platform::FolderEntry> entries{};
        const takt::Status listed{platform::list_folder(roots.path(folder), kMaxFolderEntries, entries)};
        if ((listed != takt::Status::kOk) && (listed != takt::Status::kResourceLimit)) {
            continue;
        }
        for (const platform::FolderEntry& entry : entries) {
            if (ends_with(entry.name, ".conf")) {
                files[entry.name] =
                    (entry.kind == platform::EntryKind::kFile) ? std::string{folder} + "/" + entry.name : std::string{};
            }
        }
    }
    for (const auto& entry : files) {
        if (entry.second.empty()) {
            continue;
        }
        const Expected<std::string> drop_in{core::read_small_file(roots.path(entry.second), kMaxConfigBytes)};
        if (drop_in.has_value()) {
            apply_journald(drop_in.value(), entry.second, limits);
        }
    }
    return limits;
}

void parse_logrotate(const std::string_view text, const std::string_view file, RotateRule& defaults,
                     std::vector<RotateRule>& rules, std::vector<std::string>& includes) {
    bool in_block{false};
    bool in_script{false};
    std::vector<std::string> pending{};
    RotateRule rule{};
    for (const std::string_view line : lines_of(text)) {
        if (in_script) {
            in_script = (line != "endscript");
            continue;
        }
        if (line.empty() || (line.front() == '#')) {
            continue;
        }
        const std::size_t brace{line.find('{')};
        if (!in_block && (brace != std::string_view::npos)) {
            append_words(line.substr(0U, brace), pending);
            rule = defaults;
            rule.patterns = std::move(pending);
            pending.clear();
            rule.file = std::string{file};
            in_block = true;
        } else if (in_block && (line.front() == '}')) {
            rules.push_back(std::move(rule));
            rule = RotateRule{};
            in_block = false;
        } else if (in_block && is_script_start(line)) {
            in_script = true;
        } else if (in_block) {
            apply_rotate_directive(line, rule);
        } else if ((line.front() == '/') || (line.front() == '"') || (line.front() == '\'')) {
            // The paths of a block whose '{' is on the next line.
            append_words(line, pending);
        } else if (line.compare(0U, 8U, "include ") == 0) {
            add_include(line, includes);
        } else {
            apply_rotate_directive(line, defaults);
        }
    }
}

RotateConfig read_logrotate(const platform::SystemRoots& roots) {
    RotateConfig config{};
    std::vector<std::string> queue{"/etc/logrotate.conf"};
    std::set<std::string> seen{};
    RotateRule defaults{};
    for (std::size_t index{0U}; (index < queue.size()) && (index < kMaxRotateFiles); ++index) {
        const std::string file{queue[index]};
        if (!seen.insert(file).second) {
            continue;
        }
        const Expected<std::string> text{core::read_small_file(roots.path(file), kMaxConfigBytes)};
        if (!text.has_value()) {
            continue;
        }
        config.installed = config.installed || (index == 0U);
        std::vector<std::string> includes{};
        parse_logrotate(text.value(), file, defaults, config.rules, includes);
        for (const std::string& include : includes) {
            queue_include(roots, include, queue);
        }
    }
    return config;
}

const RotateRule* rule_for(const RotateConfig& config, const std::string_view path) noexcept {
    const std::string name{path};
    for (const RotateRule& rule : config.rules) {
        for (const std::string& pattern : rule.patterns) {
            if (::fnmatch(pattern.c_str(), name.c_str(), FNM_PATHNAME) == 0) {
                return &rule;
            }
        }
    }
    return nullptr;
}

std::uint64_t period_days(const RotateRule& rule) noexcept {
    std::uint64_t days{7U};
    if ((rule.frequency == "hourly") || (rule.frequency == "daily")) {
        days = 1U;
    } else if (rule.frequency == "monthly") {
        days = 30U;
    } else if (rule.frequency == "yearly") {
        days = 365U;
    } else {
        days = 7U;
    }
    return days;
}

JournalLimit journal_limit(const JournaldLimits& limits, const std::uint64_t fs_bytes) noexcept {
    JournalLimit limit{};
    if (limits.max_use_set) {
        limit.bytes = limits.max_use;
        limit.by_default = false;
    } else {
        limit.bytes = std::min(fs_bytes / 10U, kJournalDefaultCap);
        limit.by_default = true;
    }
    return limit;
}

std::uint64_t suggested_journal_size(const std::uint64_t per_day, const std::uint64_t cap) noexcept {
    std::uint64_t size{
        std::max(round_up(saturating_multiply(per_day, kJournalDaysWanted), kJournalStep), kJournalStep)};
    if ((cap != 0U) && (size > cap)) {
        size = std::max(cap - (cap % kJournalStep), kJournalStep);
    }
    return size;
}

std::uint64_t suggested_maxsize(const std::uint64_t per_day) noexcept {
    return std::min(std::max(round_up(per_day, kMaxsizeStep), kMaxsizeStep), kMaxsizeCap);
}

std::vector<Advice> advise(const std::vector<Log>& logs, const JournaldLimits& journald, const RotateConfig& rotate,
                           const std::uint64_t journal_fs_bytes) {
    std::vector<Advice> advice{};
    for (const Log& log : logs) {
        if (advice.size() >= kMaxAdvice) {
            break;
        }
        if (log.journal) {
            advise_journal(log, journald, journal_fs_bytes, advice);
        } else {
            advise_file(log, rotate, advice);
        }
    }
    return advice;
}

Report check(const CheckOptions& options) {
    Report report{};
    report.root = options.root;
    Found found{find_logs(options.roots)};
    report.unreadable = found.unreadable;
    report.truncated = found.truncated;
    Samples samples{};
    if (!options.samples_file.empty()) {
        const Expected<std::string> text{core::read_small_file(options.samples_file, kMaxSamplesFileBytes)};
        if (text.has_value()) {
            samples = parse_samples(text.value());
        }
        add_samples(samples, found.logs, options.now);
        report.samples_saved =
            core::write_file_atomically(options.samples_file, format_samples(samples), 0600) == takt::Status::kOk;
        report.samples_file = options.samples_file;
    }
    for (Log& log : found.logs) {
        const auto place{samples.find(log.path)};
        decide_rate(log, (place == samples.end()) ? nullptr : &place->second, options.now);
        report.total_bytes += log.total_bytes();
        report.total_per_day += log.per_day;
    }
    for (const auto& entry : samples) {
        report.samples_runs = std::max(report.samples_runs, entry.second.size());
    }
    std::sort(found.logs.begin(), found.logs.end(), [](const Log& left, const Log& right) {
        if (left.per_day != right.per_day) {
            return left.per_day > right.per_day;
        }
        if (left.total_bytes() != right.total_bytes()) {
            return left.total_bytes() > right.total_bytes();
        }
        return left.path < right.path;
    });
    report.logs = std::move(found.logs);
    report.journald = read_journald(options.roots);
    report.rotate = read_logrotate(options.roots);
    takt::Result<platform::Space> space{platform::space_of(options.roots.path("/var/log/journal"))};
    if (!space.has_value()) {
        space = platform::space_of(options.roots.path("/var/log"));
    }
    const std::uint64_t fs_bytes{space.has_value() ? space.value().total : 0U};
    report.journal_limit = journal_limit(report.journald, fs_bytes);
    report.advice = advise(report.logs, report.journald, report.rotate, fs_bytes);
    return report;
}

}  // namespace house::loggrowth
