/// @file shapes.hpp
/// @brief The JSON shapes of a scanned item, a plan and a summary: the same for the CLI's --json output and the
///        server protocol (docs/ARCHITECTURE.md, 4.7), so the two are tested together.

#ifndef HOUSE_SERVER_SHAPES_HPP
#define HOUSE_SERVER_SHAPES_HPP

#include <vector>

#include "core/model/item.hpp"
#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "takt/json/json_writer.hpp"

namespace house::server {

/// `{"id", "name", "group", "scope", "state", "bytes", "files", "upper_bound", "note"}`.
void write_scan_item(takt::JsonWriter& writer, const core::Item& item, const core::Measurement& measurement);

/// `{"id", "name", "description", "group", "scope", "tags", "paths", "checked_by_default", "count_in_total",
/// "recyclable", "needs_restart_check"}`: what a window shows of an item before it is measured (the scan's
/// `started` event).
void write_item_info(takt::JsonWriter& writer, const core::Item& item);

/// `{"id", "created", "expires", "dry_run", "estimated_bytes", "items": [{"id", "name", "estimated_bytes",
/// "roots": [...], "commands": [...], "skipped": [...]}]}`; names come from @p items.
void write_plan(takt::JsonWriter& writer, const core::Plan& plan, const std::vector<core::Item>& items);

/// `{"dry_run", "cancelled", "freed_bytes", "removed_bytes", "items": [{"id", "name", "outcome", ...}]}`.
void write_summary(takt::JsonWriter& writer, const core::Summary& summary, const std::vector<core::Item>& items);

}  // namespace house::server

#endif  // HOUSE_SERVER_SHAPES_HPP
