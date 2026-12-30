/// @file render.hpp
/// @brief What `scan`, `plan` and `clean` print: the scan table, the plan, the summary, as text for people and as
///        JSON (schema 1). Pure functions of the engine's data, so tests can check the text.

#ifndef HOUSE_CLI_RENDER_HPP
#define HOUSE_CLI_RENDER_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/model/item.hpp"
#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"

namespace house::cli {

/// One scanned item with what the scan found; the pointers must outlive the entry.
struct ScanEntry final {
    const core::Item* item{nullptr};
    const core::Measurement* measurement{nullptr};
};

/// Orders @p entries by group (the order of the safety tiers), keeping the providers' order inside a group.
void sort_for_display(std::vector<ScanEntry>& entries);

/// @return the size cell: "1.5 GiB", "up to 1.5 GiB" when part is shared, "at least 1.5 GiB" when partly unreadable,
///         "-" when nothing was measured.
[[nodiscard]] std::string size_text(const core::Measurement& measurement);

/// @return what to say besides the size: "not on this machine", "needs root"..., empty for a plain measured item.
[[nodiscard]] std::string state_note(const core::Measurement& measurement);

/// The sum of the measured sizes of the items that count in the total (not the ones whose size is part of another's).
struct ScanTotal final {
    std::uint64_t bytes{0U};
    std::size_t items{0U};         ///< items counted
    bool partly_estimated{false};  ///< some size is "up to" or "at least"
};
[[nodiscard]] ScanTotal scan_total(const std::vector<ScanEntry>& entries);

/// The scan as a table (items not on this machine are left out, and counted in a last line) and its total.
/// @p width is the terminal's width, 0 for no limit.
[[nodiscard]] std::string render_scan_text(const std::vector<ScanEntry>& entries, std::uint32_t width);

/// `{"schema": 1, "items": [...], "total_bytes": N}`, every entry included. Empty when it cannot be written.
[[nodiscard]] std::string render_scan_json(const std::vector<ScanEntry>& entries);

/// @return the plan for a person to read: per item its roots with their action and size, each command in full, and
///         what was left out with the reason; then the total estimate.
[[nodiscard]] std::string render_plan_text(const core::Plan& plan, const std::vector<core::Item>& items);

/// @return how many items of @p plan have something to do.
[[nodiscard]] std::size_t plan_work_count(const core::Plan& plan) noexcept;

/// @return the arguments of a command as a shell would take them: those with spaces or quotes in single quotes.
[[nodiscard]] std::string command_text(const std::vector<std::string>& arguments);

/// The summary of a clean: what happened per item, then what was freed, and the honest notes.
[[nodiscard]] std::string render_summary_text(const core::Summary& summary, const std::vector<core::Item>& items,
                                              std::uint32_t width);

/// `{"schema": 1, "plan": {...}}`, and with @p summary also `"summary": {...}`. Empty when it cannot be written.
[[nodiscard]] std::string render_plan_json(const core::Plan& plan, const std::vector<core::Item>& items,
                                           const core::Summary* summary);

}  // namespace house::cli

#endif  // HOUSE_CLI_RENDER_HPP
