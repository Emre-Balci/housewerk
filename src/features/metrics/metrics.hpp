/// @file metrics.hpp
/// @brief `housewerk metrics`: what a scan found and what the history says was freed, in the Prometheus text format,
/// for
///        node_exporter's textfile collector or anything that reads it (docs/FEATURES.md, 9, item 4).
///
/// Pure: the command (metrics_cli.cpp) scans, finds each item's mount point and reads the history; this file adds
/// them up and writes the text. The metric names, HELP texts and label values are English and untranslated: they
/// are read by Prometheus and by the rules and dashboards written against them, like JSON.

#ifndef HOUSE_FEATURES_METRICS_METRICS_HPP
#define HOUSE_FEATURES_METRICS_METRICS_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/measurement.hpp"
#include "core/store/history.hpp"

namespace house::metrics {

/// What the cleaner could free in one group on one file system.
struct GroupSpace final {
    std::string group;       ///< core::group_name()
    std::string mountpoint;  ///< empty for items not on a file system (container images, packages)
    std::uint64_t bytes{0U};
    std::uint64_t items{0U};  ///< items with something to clean
};

/// Everything one run of `housewerk metrics` reports.
struct Snapshot final {
    /// One per group and file system where something can be cleaned, sorted by group, then mount point.
    std::vector<GroupSpace> space;
    /// Items that could not be measured in this run: needs root, a tool is missing, the probe failed, the time limit.
    std::uint64_t unmeasured{0U};
    bool complete{true};              ///< every item was measured before the scan's time limit
    std::uint64_t duration_ms{0U};    ///< how long the scan took
    std::int64_t timestamp{0};        ///< when the scan ended, seconds since the epoch (core::wall_now())
    bool has_history{false};          ///< the history could be read (a missing file is an empty history)
    std::uint64_t history_freed{0U};  ///< free space gained by the cleans the history keeps, dry runs left out
    std::uint64_t history_cleans{0U};
    std::int64_t last_clean{0};  ///< seconds since the epoch of the newest of those cleans; 0 when none
    std::string version;         ///< Housewerk's version
};

/// Adds @p measurement of an item of @p group on the file system mounted at @p mountpoint to @p snapshot: its bytes and
/// one item when it has content (core::Measurement::has_content()); one unmeasured item when it could not be measured.
/// Nothing for an item that was measured and is empty or absent.
void add_measurement(Snapshot& snapshot, std::string_view group, std::string_view mountpoint,
                     const core::Measurement& measurement);

/// Adds up the cleans of @p entries (dry runs left out) and sets has_history.
void add_history(Snapshot& snapshot, const std::vector<core::HistoryEntry>& entries);

/// @return @p text as a Prometheus label value: backslash, double quote and newline escaped.
[[nodiscard]] std::string escape_label(std::string_view text);

/// @return @p snapshot in the Prometheus text exposition format (version 0.0.4): HELP and TYPE lines before each
///         metric, the series of housewerk_reclaimable_bytes and housewerk_reclaimable_items in the order of
///         Snapshot::space, the history's metrics only when has_history, and a final newline.
[[nodiscard]] std::string render(const Snapshot& snapshot);

}  // namespace house::metrics

#endif  // HOUSE_FEATURES_METRICS_METRICS_HPP
