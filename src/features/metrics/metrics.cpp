#include "features/metrics/metrics.hpp"

#include <algorithm>
#include <utility>

namespace house::metrics {

namespace {

constexpr std::uint64_t kMsPerSecond{1000U};

/// "3.214" for 3214 milliseconds.
[[nodiscard]] std::string seconds_text(const std::uint64_t ms) {
    const std::uint64_t fraction{ms % kMsPerSecond};
    std::string digits{std::to_string(fraction)};
    digits.insert(0U, 3U - std::min<std::size_t>(digits.size(), 3U), '0');
    return std::to_string(ms / kMsPerSecond) + "." + digits;
}

void header(std::string& text, const std::string_view name, const std::string_view help, const std::string_view type) {
    text += "# HELP ";
    text += name;
    text += ' ';
    text += help;
    text += "\n# TYPE ";
    text += name;
    text += ' ';
    text += type;
    text += '\n';
}

void sample(std::string& text, const std::string_view name, const std::string_view labels, const std::string& value) {
    text += name;
    text += labels;
    text += ' ';
    text += value;
    text += '\n';
}

[[nodiscard]] std::string space_labels(const GroupSpace& space) {
    return "{group=\"" + escape_label(space.group) + "\",mountpoint=\"" + escape_label(space.mountpoint) + "\"}";
}

[[nodiscard]] bool is_measured(const core::MeasureState state) noexcept {
    return (state == core::MeasureState::kMeasured) || (state == core::MeasureState::kPartial) ||
           (state == core::MeasureState::kAbsent);
}

void render_space(std::string& text, const Snapshot& snapshot) {
    header(text, "housewerk_reclaimable_bytes",
           "Space the cleaner could free, by group and file system: an estimate (caches refill; shared space is "
           "counted as an upper bound). Only groups and file systems with something to clean have a series.",
           "gauge");
    for (const GroupSpace& space : snapshot.space) {
        sample(text, "housewerk_reclaimable_bytes", space_labels(space), std::to_string(space.bytes));
    }
    header(text, "housewerk_reclaimable_items", "Items with something to clean, by group and file system.", "gauge");
    for (const GroupSpace& space : snapshot.space) {
        sample(text, "housewerk_reclaimable_items", space_labels(space), std::to_string(space.items));
    }
}

void render_scan(std::string& text, const Snapshot& snapshot) {
    header(text, "housewerk_scan_unmeasured_items",
           "Items this scan could not measure (needs root, a tool is missing, the probe failed, the time limit).",
           "gauge");
    sample(text, "housewerk_scan_unmeasured_items", "", std::to_string(snapshot.unmeasured));
    header(text, "housewerk_scan_complete", "1 when every item was measured before the scan's time limit, else 0.",
           "gauge");
    sample(text, "housewerk_scan_complete", "", snapshot.complete ? "1" : "0");
    header(text, "housewerk_scan_duration_seconds", "How long the scan took.", "gauge");
    sample(text, "housewerk_scan_duration_seconds", "", seconds_text(snapshot.duration_ms));
    header(text, "housewerk_scan_timestamp_seconds", "When the scan ended, in seconds since the epoch.", "gauge");
    sample(text, "housewerk_scan_timestamp_seconds", "", std::to_string(snapshot.timestamp));
}

void render_history(std::string& text, const Snapshot& snapshot) {
    // Gauges, not counters: the history keeps only its newest entries, so these can go down.
    header(text, "housewerk_history_freed_bytes",
           "Free space gained by the cleans the history keeps (its newest entries), dry runs left out.", "gauge");
    sample(text, "housewerk_history_freed_bytes", "", std::to_string(snapshot.history_freed));
    header(text, "housewerk_history_cleans", "Cleans the history keeps, dry runs left out.", "gauge");
    sample(text, "housewerk_history_cleans", "", std::to_string(snapshot.history_cleans));
    if (snapshot.history_cleans != 0U) {
        header(text, "housewerk_last_clean_timestamp_seconds",
               "When the newest clean in the history ran, in seconds since the epoch.", "gauge");
        sample(text, "housewerk_last_clean_timestamp_seconds", "", std::to_string(snapshot.last_clean));
    }
}

}  // namespace

void add_measurement(Snapshot& snapshot, const std::string_view group, const std::string_view mountpoint,
                     const core::Measurement& measurement) {
    if (!is_measured(measurement.state)) {
        ++snapshot.unmeasured;
        return;
    }
    if (!measurement.has_content()) {
        return;
    }
    using Key = std::pair<std::string_view, std::string_view>;
    const auto at{std::lower_bound(
        snapshot.space.begin(), snapshot.space.end(), Key{group, mountpoint},
        [](const GroupSpace& space, const Key& key) { return Key{space.group, space.mountpoint} < key; })};
    GroupSpace* target{nullptr};
    if ((at != snapshot.space.end()) && (at->group == group) && (at->mountpoint == mountpoint)) {
        target = &*at;
    } else {
        target = &*snapshot.space.insert(at, GroupSpace{std::string{group}, std::string{mountpoint}, 0U, 0U});
    }
    target->bytes += measurement.bytes;
    ++target->items;
}

void add_history(Snapshot& snapshot, const std::vector<core::HistoryEntry>& entries) {
    snapshot.has_history = true;
    for (const core::HistoryEntry& entry : entries) {
        if (!entry.dry_run) {
            snapshot.history_freed += entry.freed_bytes;
            ++snapshot.history_cleans;
            snapshot.last_clean = std::max(snapshot.last_clean, entry.time);
        }
    }
}

std::string escape_label(const std::string_view text) {
    std::string escaped{};
    escaped.reserve(text.size());
    for (const char letter : text) {
        if (letter == '\\') {
            escaped += "\\\\";
        } else if (letter == '"') {
            escaped += "\\\"";
        } else if (letter == '\n') {
            escaped += "\\n";
        } else {
            escaped += letter;
        }
    }
    return escaped;
}

std::string render(const Snapshot& snapshot) {
    std::string text{};
    render_space(text, snapshot);
    render_scan(text, snapshot);
    if (snapshot.has_history) {
        render_history(text, snapshot);
    }
    header(text, "housewerk_info", "The version of Housewerk that wrote these metrics.", "gauge");
    sample(text, "housewerk_info", "{version=\"" + escape_label(snapshot.version) + "\"}", "1");
    return text;
}

}  // namespace house::metrics
