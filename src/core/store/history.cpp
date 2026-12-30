#include "core/store/history.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <utility>

#include "core/clock.hpp"
#include "core/json_text.hpp"
#include "core/store/atomic_file.hpp"
#include "platform/output.hpp"
#include "platform/paths.hpp"
#include "takt/json/json_reader.hpp"
#include "takt/json/json_writer.hpp"
#include "takt/protocol/text.hpp"

namespace house::core {

namespace {

constexpr std::size_t kMaxItemsPerEntry{100000U};

[[nodiscard]] takt::Status read_history_item(takt::JsonReader& reader, HistoryItem& item) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (takt::equals(name, "id")) {
            member = read_json_string(reader, item.id);
        } else if (takt::equals(name, "outcome")) {
            std::string text{};
            member = read_json_string(reader, text);
            if (takt::is_ok(member) && !parse_outcome(text, item.outcome)) {
                member = takt::Status::kInvalidArgument;
            }
        } else if (takt::equals(name, "removed_bytes")) {
            member = takt::read_unsigned(reader, item.removed_bytes);
        } else if (takt::equals(name, "files")) {
            member = takt::read_unsigned(reader, item.files);
        } else if (takt::equals(name, "errors")) {
            member = takt::read_unsigned(reader, item.errors);
        } else {
            member = reader.skip_value();
        }
        return member;
    });
}

[[nodiscard]] takt::Status read_history_items(takt::JsonReader& reader, std::vector<HistoryItem>& items) {
    std::vector<HistoryItem> read{};
    const takt::Status status{takt::for_each_element(reader, [&](const std::size_t) noexcept {
        takt::Status element{takt::Status::kResourceLimit};
        if (read.size() < kMaxItemsPerEntry) {
            HistoryItem item{};
            element = read_history_item(reader, item);
            if (takt::is_ok(element)) {
                read.push_back(std::move(item));
            }
        }
        return element;
    })};
    if (takt::is_ok(status)) {
        items = std::move(read);
    }
    return status;
}

[[nodiscard]] takt::Status read_history_members(takt::JsonReader& reader, HistoryEntry& entry) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (takt::equals(name, "time")) {
            member = takt::read_signed(reader, entry.time);
        } else if (takt::equals(name, "plan_id")) {
            member = read_json_string(reader, entry.plan_id);
        } else if (takt::equals(name, "user")) {
            member = read_json_string(reader, entry.user);
        } else if (takt::equals(name, "dry_run")) {
            member = reader.read_bool(entry.dry_run);
        } else if (takt::equals(name, "scheduled")) {
            member = reader.read_bool(entry.scheduled);
        } else if (takt::equals(name, "freed_bytes")) {
            member = takt::read_unsigned(reader, entry.freed_bytes);
        } else if (takt::equals(name, "removed_bytes")) {
            member = takt::read_unsigned(reader, entry.removed_bytes);
        } else if (takt::equals(name, "items")) {
            member = read_history_items(reader, entry.items);
        } else {
            member = reader.skip_value();
        }
        return member;
    });
}

/// Calls @p visit(line) for each non-empty line of @p text, oldest first; at most text.size() lines.
template <typename Visit>
void for_each_line(const std::string_view text, const Visit& visit) {
    std::size_t start{0U};
    for (std::size_t round{0U}; (start < text.size()) && (round < text.size()); ++round) {
        const std::size_t end{std::min(text.find('\n', start), text.size())};
        if (end > start) {
            visit(text.substr(start, end - start));
        }
        start = end + 1U;
    }
}

[[nodiscard]] std::size_t count_lines(const std::string_view text) {
    std::size_t count{0U};
    for_each_line(text, [&](const std::string_view) { ++count; });
    return count;
}

/// The newest @p keep lines of @p text, each ending in a newline.
[[nodiscard]] std::string newest_lines(const std::string_view text, const std::size_t keep) {
    const std::size_t total{count_lines(text)};
    const std::size_t skip{(total > keep) ? (total - keep) : 0U};
    std::string kept{};
    std::size_t index{0U};
    for_each_line(text, [&](const std::string_view line) {
        if (index >= skip) {
            kept += line;
            kept += '\n';
        }
        ++index;
    });
    return kept;
}

/// Adds @p line (ending in a newline) to the file @p name in @p folder; a half line left by a crash is closed first.
[[nodiscard]] takt::Status append_line(const FileDescriptor& folder, const std::string& name,
                                       const std::string_view line, const std::size_t max_file_bytes, bool& too_large) {
    takt::Status status{takt::Status::kOk};
    const FileDescriptor file{::openat(folder.get(), name.c_str(),
                                       O_RDWR | O_APPEND | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC,
                                       S_IRUSR | S_IWUSR)};
    struct stat info{};
    if (!file.valid() || (::fstat(file.get(), &info) != 0)) {
        status = takt::Status::kSystemError;
    } else if (!S_ISREG(info.st_mode)) {
        status = takt::Status::kInvalidArgument;
    } else if (info.st_size > static_cast<off_t>(max_file_bytes)) {
        too_large = true;
    } else {
        std::string text{};
        if (info.st_size > 0) {
            char last{'\n'};
            const ssize_t count{::pread(file.get(), &last, 1U, info.st_size - 1)};
            if ((count == 1) && (last != '\n')) {
                text += '\n';
            }
        }
        text += line;
        status = platform::write_all(file.get(), text);
    }
    return status;
}

}  // namespace

HistoryEntry make_history_entry(const Summary& summary, std::string plan_id, std::string user, const bool scheduled) {
    HistoryEntry entry{};
    entry.time = wall_now();
    entry.plan_id = std::move(plan_id);
    entry.user = std::move(user);
    entry.dry_run = summary.dry_run;
    entry.scheduled = scheduled;
    entry.freed_bytes = summary.freed_bytes;
    entry.removed_bytes = summary.removed_bytes;
    entry.items.reserve(summary.items.size());
    for (const ItemResult& result : summary.items) {
        HistoryItem item{};
        item.id = result.item_id;
        item.outcome = result.outcome;
        item.removed_bytes = result.removed_bytes;
        item.files = result.files;
        item.errors = result.errors;
        entry.items.push_back(std::move(item));
    }
    return entry;
}

std::string serialize_history_entry(const HistoryEntry& entry) {
    return write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("time");
        writer.signed_number(entry.time);
        writer.key("plan_id");
        writer.string(entry.plan_id);
        writer.key("user");
        writer.string(entry.user);
        writer.key("dry_run");
        writer.boolean(entry.dry_run);
        writer.key("scheduled");
        writer.boolean(entry.scheduled);
        writer.key("freed_bytes");
        writer.unsigned_number(entry.freed_bytes);
        writer.key("removed_bytes");
        writer.unsigned_number(entry.removed_bytes);
        writer.key("items");
        writer.begin_array();
        for (const HistoryItem& item : entry.items) {
            writer.begin_object();
            writer.key("id");
            writer.string(item.id);
            writer.key("outcome");
            writer.string(outcome_name(item.outcome));
            writer.key("removed_bytes");
            writer.unsigned_number(item.removed_bytes);
            writer.key("files");
            writer.unsigned_number(item.files);
            writer.key("errors");
            writer.unsigned_number(item.errors);
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    });
}

Expected<HistoryEntry> parse_history_entry(const std::string_view line) {
    HistoryEntry entry{};
    takt::JsonReader reader{takt::Span<const char>{line.data(), line.size()}};
    takt::Status status{read_history_members(reader, entry)};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    return takt::is_ok(status) ? Expected<HistoryEntry>::success(std::move(entry))
                               : Expected<HistoryEntry>::failure(status);
}

History::History(std::string file, const std::size_t max_entries)
    : file_{std::move(file)}, max_entries_{std::max<std::size_t>(max_entries, 1U)} {}

takt::Status History::append(const HistoryEntry& entry) {
    std::string line{serialize_history_entry(entry)};
    takt::Status status{takt::Status::kResourceLimit};
    if (!line.empty()) {
        line += '\n';
        const std::scoped_lock lock{mutex_};
        const Expected<std::string> normalized{platform::normalize_path(file_)};
        status = normalized.status();
        if (normalized.has_value()) {
            Expected<FileDescriptor> folder{open_folder(platform::parent_of(normalized.value()), true)};
            status = folder.status();
            if (folder.has_value()) {
                const FileDescriptor directory{folder.take()};
                bool too_large{false};
                status = append_line(directory, std::string{platform::name_of(normalized.value())}, line, kMaxFileBytes,
                                     too_large);
                if (too_large) {
                    // Not read, not trusted: only this entry is kept.
                    status = write_file_atomically(file_, line, S_IRUSR | S_IWUSR);
                } else if (takt::is_ok(status)) {
                    const Expected<std::string> content{read_small_file(file_, kMaxFileBytes)};
                    status = content.status();
                    if (content.has_value() && (count_lines(content.value()) > max_entries_)) {
                        status = write_file_atomically(file_, newest_lines(content.value(), max_entries_),
                                                       S_IRUSR | S_IWUSR);
                    }
                } else {
                    // The error of appending is reported.
                }
            }
        }
    }
    return status;
}

Expected<std::vector<HistoryEntry>> History::read(std::uint64_t* const skipped) const {
    using Result = Expected<std::vector<HistoryEntry>>;
    const Expected<std::string> content{read_small_file(file_, kMaxFileBytes)};
    Result result{Result::failure(takt::Status::kInvalidArgument)};
    if (content.has_value() || (content.status() == takt::Status::kNotFound)) {
        std::vector<HistoryEntry> entries{};
        std::uint64_t malformed{0U};
        if (content.has_value()) {
            for_each_line(content.value(), [&](const std::string_view line) {
                Expected<HistoryEntry> parsed{parse_history_entry(line)};
                if (parsed.has_value()) {
                    entries.push_back(parsed.take());
                } else {
                    ++malformed;
                }
            });
        }
        if (skipped != nullptr) {
            *skipped = malformed;
        }
        result = Result::success(std::move(entries));
    } else {
        result = Result::failure(content.status());
    }
    return result;
}

}  // namespace house::core
