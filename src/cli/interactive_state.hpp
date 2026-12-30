/// @file interactive_state.hpp
/// @brief What `housewerk interactive` works out without a terminal or an engine: reading a line typed at the prompt
///        (numbers, ranges, commands), the ticks of the list, the ticks as settings, and the text of the list.
///        Pure functions, so tests can check them.

#ifndef HOUSE_CLI_INTERACTIVE_STATE_HPP
#define HOUSE_CLI_INTERACTIVE_STATE_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "cli/render.hpp"
#include "core/model/item.hpp"
#include "core/model/measurement.hpp"
#include "core/store/settings.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// What a line typed at the prompt asks for.
enum class PromptCommand : std::uint8_t {
    kEmpty,    ///< nothing typed
    kToggle,   ///< numbers: toggle those items
    kAll,      ///< a: tick everything
    kNone,     ///< n: tick nothing
    kGroup,    ///< g GROUP: toggle a group
    kList,     ///< l
    kPlan,     ///< p
    kClean,    ///< c
    kSave,     ///< s
    kHelp,     ///< h or ?
    kQuit,     ///< q
    kInvalid,  ///< not understood: `message` says why
};

struct PromptLine final {
    PromptCommand command{PromptCommand::kEmpty};
    /// kToggle: the positions in the list (0-based, each once, in the order typed).
    std::vector<std::size_t> positions;
    core::Group group{core::Group::kSafe};  ///< kGroup
    std::string message;                    ///< kInvalid: one line for the person
};

/// Reads "3", "2-5", "1,4,7-9" (commas or spaces between the parts) against a list of @p count items, whose numbers
/// are 1 to @p count. A number typed twice counts once.
/// @return kOk with @p positions (0-based); kInvalidArgument with a sentence in @p error: a bad number, 0, a number
///         past the list, a range that runs backwards, nothing at all.
[[nodiscard]] takt::Status parse_number_list(std::string_view text, std::size_t count,
                                             std::vector<std::size_t>& positions, std::string& error);

/// Reads a line typed at the prompt for a list of @p count items. Case and spaces around are ignored.
[[nodiscard]] PromptLine parse_prompt_line(std::string_view line, std::size_t count);

/// One line of the list: the position of its item in Session::items(), and what the scan found.
struct ListRow final {
    std::size_t item_index{0U};
    ScanEntry entry;
};

/// The rows to show: the items that are on this machine and may be cleaned (not "not on this machine", not the
/// reference group), by group in the order of the safety tiers and inside a group in the providers' order.
/// @p measurements[k] is the measurement of items[k]; both must outlive the rows.
[[nodiscard]] std::vector<ListRow> make_rows(const std::vector<core::Item>& items,
                                             const std::vector<core::Measurement>& measurements);

/// @return the ticks of @p rows: true for the rows whose item index is in @p ticked_items (as `clean --ticked` finds
///         them from the settings).
[[nodiscard]] std::vector<bool> ticks_for_rows(const std::vector<ListRow>& rows,
                                               const std::vector<std::size_t>& ticked_items);

/// Flips the ticks at @p positions (positions past the end are ignored).
void toggle_positions(std::vector<bool>& ticks, const std::vector<std::size_t>& positions);

/// Ticks every row of @p group, or unticks them when all were ticked already.
/// @return how many rows @p group has (0: nothing was changed).
[[nodiscard]] std::size_t toggle_group(std::vector<bool>& ticks, const std::vector<ListRow>& rows, core::Group group);

/// @return the item indexes of the ticked rows, in the order of the rows.
[[nodiscard]] std::vector<std::size_t> ticked_items(const std::vector<ListRow>& rows, const std::vector<bool>& ticks);

/// Writes the ticks into @p settings as the difference from checked_by_default: an item ticked that is not ticked by
/// default goes to `checked`, one unticked that is goes to `unchecked`; the other rows' ids are taken out of both
/// lists. Ids of items that are not rows (not on this machine) stay as they were.
void ticks_to_settings(const std::vector<ListRow>& rows, const std::vector<bool>& ticks, core::Settings& settings);

/// The list as a table (number, tick, group, item, size, note) and a line with how many are ticked and their size.
/// @p width is the terminal's width, 0 for no limit.
[[nodiscard]] std::string render_list(const std::vector<ListRow>& rows, const std::vector<bool>& ticks,
                                      std::uint32_t width);

/// The commands, one per line.
[[nodiscard]] std::string help_text();

}  // namespace house::cli

#endif  // HOUSE_CLI_INTERACTIVE_STATE_HPP
