#include "cli/selection.hpp"
#include "core/text.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::uint8_t kScanBit{1U};
constexpr std::uint8_t kPlanBit{2U};
constexpr std::uint8_t kCleanBit{4U};
constexpr std::uint8_t kAllBits{kScanBit | kPlanBit | kCleanBit};
constexpr std::uint8_t kPlanCleanBits{kPlanBit | kCleanBit};

struct OptionSpec final {
    std::string_view name;
    bool takes_value;
    bool repeatable;
    std::uint8_t commands;  ///< the commands that accept it
};

constexpr std::array<OptionSpec, 15U> kOptions{{
    {"json", false, false, kAllBits},
    {"group", true, false, kAllBits},
    {"mount", true, false, kAllBits},
    {"user", true, false, kAllBits},
    {"all-users", false, false, kAllBits},
    {"custom-items", true, false, kAllBits},
    {"tag", true, false, kScanBit},
    {"item", true, true, kPlanCleanBits},
    {"ticked", false, false, kPlanCleanBits},
    {"dry-run", false, false, kPlanCleanBits},
    {"yes", false, false, kPlanCleanBits},
    {"trash", false, false, kPlanCleanBits},
    {"no-trash", false, false, kPlanCleanBits},
    {"snapshot", false, false, kCleanBit},
    {"scheduled", false, false, kCleanBit},
}};

[[nodiscard]] std::uint8_t command_bit(const CommandKind kind) noexcept {
    std::uint8_t bit{kScanBit};
    if (kind == CommandKind::kPlan) {
        bit = kPlanBit;
    } else if (kind == CommandKind::kClean) {
        bit = kCleanBit;
    } else {
        // kScan.
    }
    return bit;
}

[[nodiscard]] bool contains(const std::vector<std::string>& list, const std::string_view text) noexcept {
    return std::any_of(list.begin(), list.end(), [text](const std::string& entry) noexcept { return entry == text; });
}

[[nodiscard]] takt::Status bad_value(std::string& error, const std::string_view text) {
    error = std::string{text};
    return takt::Status::kInvalidArgument;
}

/// Reads --group=G,..: names of groups, each once.
[[nodiscard]] takt::Status apply_groups(const std::string_view value, CommandOptions& options, std::string& error) {
    std::vector<std::string> names{};
    takt::Status status{takt::Status::kOk};
    if (!split_list(value, names)) {
        status = bad_value(error, tr("--group: a comma-separated list of group names is needed"));
    }
    for (std::size_t index{0U}; takt::is_ok(status) && (index < names.size()); ++index) {
        core::Group group{core::Group::kSafe};
        if (!takt::is_ok(core::parse_group(names[index], group))) {
            status = bad_value(error, fill(tr("--group: unknown group \"{0}\""), {names[index]}));
        } else if (std::find(options.groups.begin(), options.groups.end(), group) == options.groups.end()) {
            options.groups.push_back(group);
        } else {
            // Named twice: once is enough.
        }
    }
    return status;
}

/// Stores the flag @p name (an option without a value) in @p options. @return false for a name that is no flag.
[[nodiscard]] bool apply_flag(const std::string_view name, CommandOptions& options) noexcept {
    bool known{true};
    if (name == "json") {
        options.json = true;
    } else if (name == "all-users") {
        options.all_users = true;
    } else if (name == "ticked") {
        options.ticked = true;
    } else if (name == "dry-run") {
        options.dry_run = true;
    } else if (name == "yes") {
        options.yes = true;
    } else if (name == "trash") {
        options.trash = true;
    } else if (name == "no-trash") {
        options.no_trash = true;
    } else if (name == "snapshot") {
        options.snapshot = true;
    } else if (name == "scheduled") {
        options.scheduled = true;
    } else {
        known = false;
    }
    return known;
}

/// Stores the value of the option @p name in @p options.
[[nodiscard]] takt::Status apply_option(const std::string_view name, const std::string_view value,
                                        CommandOptions& options, std::string& error) {
    takt::Status status{takt::Status::kOk};
    if (apply_flag(name, options)) {
        // A flag has no value.
    } else if (name == "mount") {
        options.mount = std::string{value};
    } else if (name == "custom-items") {
        options.custom_items = std::string{value};
    } else if (name == "item") {
        if (!core::is_valid_item_id(value)) {
            status = bad_value(error, fill(tr("--item: \"{0}\" is not an item id"), {value}));
        } else if (!contains(options.items, value)) {
            options.items.emplace_back(value);
        } else {
            // Named twice: once is enough.
        }
    } else if (name == "group") {
        status = apply_groups(value, options, error);
    } else if (name == "tag") {
        if (!split_list(value, options.tags)) {
            status = bad_value(error, tr("--tag: a comma-separated list of tags is needed"));
        }
    } else if (name == "user") {
        if (!split_list(value, options.users)) {
            status = bad_value(error, tr("--user: a comma-separated list of account names is needed"));
        }
    } else {
        status = bad_value(error, fill(tr("unknown option --{0}"), {name}));
    }
    return status;
}

[[nodiscard]] const OptionSpec* find_spec(const std::string_view name) noexcept {
    const OptionSpec* found{nullptr};
    for (const OptionSpec& spec : kOptions) {
        if (spec.name == name) {
            found = &spec;
        }
    }
    return found;
}

/// Checks and applies the option written @p body (after its dashes).
[[nodiscard]] takt::Status apply_token(const std::uint8_t command, const std::string_view body,
                                       std::array<bool, kOptions.size()>& seen, CommandOptions& options,
                                       std::string& error) {
    const std::size_t equals{body.find('=')};
    const std::string_view name{body.substr(0U, equals)};
    const bool has_value{equals != std::string_view::npos};
    const std::string_view value{has_value ? body.substr(equals + 1U) : std::string_view{}};
    const OptionSpec* const spec{find_spec(name)};
    takt::Status status{takt::Status::kInvalidArgument};
    if ((spec == nullptr) || ((spec->commands & command) == 0U)) {
        error = fill(tr("unknown option --{0}"), {name});
    } else if (spec->takes_value && (!has_value || value.empty())) {
        error = fill(tr("--{0} needs a value: --{0}=..."), {name});
    } else if (!spec->takes_value && has_value) {
        error = fill(tr("--{0} takes no value"), {name});
    } else {
        bool& was_seen{seen[static_cast<std::size_t>(spec - kOptions.data())]};
        if (was_seen && !spec->repeatable) {
            error = fill(tr("--{0} is given twice"), {name});
        } else {
            was_seen = true;
            status = apply_option(name, value, options, error);
        }
    }
    return status;
}

}  // namespace

SelectionKind CommandOptions::selection() const noexcept {
    SelectionKind chosen{SelectionKind::kNone};
    if (scheduled && ticked) {
        chosen = SelectionKind::kTicked;  // --group only narrows what is ticked
    } else if (!groups.empty()) {
        chosen = SelectionKind::kGroups;
    } else if (!items.empty()) {
        chosen = SelectionKind::kItems;
    } else if (ticked) {
        chosen = SelectionKind::kTicked;
    } else {
        // None given.
    }
    return chosen;
}

bool split_list(const std::string_view text, std::vector<std::string>& parts) {
    bool good{!text.empty()};
    std::size_t begin{0U};
    // One pass per element: at most text.size() + 1.
    for (std::size_t pass{0U}; good && (begin <= text.size()) && (pass <= text.size()); ++pass) {
        const std::size_t comma{text.find(',', begin)};
        const std::size_t end{(comma == std::string_view::npos) ? text.size() : comma};
        if (end == begin) {
            good = false;
        } else {
            const std::string_view part{text.substr(begin, end - begin)};
            if (!contains(parts, part)) {
                parts.emplace_back(part);
            }
        }
        begin = end + 1U;
    }
    return good;
}

namespace {

// The rules between options, checked once every token is read.
takt::Status check_combination(const CommandKind kind, CommandOptions& options, std::string& error) {
    takt::Status status{takt::Status::kOk};
    if (!options.users.empty() && options.all_users) {
        error = std::string{tr("--user and --all-users cannot be used together")};
        status = takt::Status::kInvalidArgument;
    }
    if (takt::is_ok(status) && options.trash && options.no_trash) {
        error = std::string{tr("--trash and --no-trash cannot be used together")};
        status = takt::Status::kInvalidArgument;
    }
    if (takt::is_ok(status) && options.scheduled) {
        // What a timer runs: the ticked items (of the groups named), and nobody is there to be asked.
        if (!options.ticked || !options.items.empty()) {
            error = std::string{
                tr("--scheduled cleans the ticked items: use it with --ticked (and --group=G,.. to narrow them)")};
            status = takt::Status::kInvalidArgument;
        }
        options.yes = true;
    }
    if (takt::is_ok(status) && (kind != CommandKind::kScan)) {
        const bool groups_narrow{options.scheduled && options.ticked};
        const int kinds{static_cast<int>(!options.groups.empty() && !groups_narrow) +
                        static_cast<int>(!options.items.empty()) + static_cast<int>(options.ticked)};
        if (kinds != 1) {
            error = std::string{(kinds == 0) ? tr("choose what to clean: --group=G,.. or --item=ID ... or --ticked")
                                             : tr("choose one of --group, --item and --ticked, not several")};
            status = takt::Status::kInvalidArgument;
        }
    }
    if (takt::is_ok(status) && (kind == CommandKind::kClean) && options.json && !options.yes && !options.dry_run) {
        error = std::string{tr("--json needs --yes or --dry-run: nobody can be asked on a terminal that shows JSON")};
        status = takt::Status::kInvalidArgument;
    }
    return status;
}

}  // namespace

takt::Status parse_command_options(const CommandKind kind, const takt::Span<const std::string_view> tokens,
                                   CommandOptions& options, std::string& error) {
    options = CommandOptions{};
    options.kind = kind;
    const std::uint8_t bit{command_bit(kind)};
    std::array<bool, kOptions.size()> seen{};
    takt::Status status{takt::Status::kOk};
    bool end_of_options{false};
    for (std::size_t index{0U}; (index < tokens.size()) && takt::is_ok(status); ++index) {
        const std::string_view token{tokens[index]};
        if (!end_of_options && (token == "--")) {
            end_of_options = true;
        } else if (end_of_options || (token.substr(0U, 2U) != "--")) {
            error = fill(tr("unexpected argument \"{0}\""), {token});
            status = takt::Status::kInvalidArgument;
        } else {
            status = apply_token(bit, token.substr(2U), seen, options, error);
        }
    }
    if (takt::is_ok(status)) {
        status = check_combination(kind, options, error);
    }
    return status;
}

std::vector<std::size_t> indexes_in(const std::vector<core::Item>& items, const std::vector<core::Group>& groups,
                                    const std::vector<std::string>& tags) {
    std::vector<std::size_t> indexes{};
    for (std::size_t index{0U}; index < items.size(); ++index) {
        const core::Item& item{items[index]};
        const bool group_ok{groups.empty() || (std::find(groups.begin(), groups.end(), item.group) != groups.end())};
        bool tag_ok{tags.empty()};
        for (std::size_t tag{0U}; !tag_ok && (tag < tags.size()); ++tag) {
            tag_ok = item.has_tag(tags[tag]);
        }
        if (group_ok && tag_ok) {
            indexes.push_back(index);
        }
    }
    return indexes;
}

std::string first_unknown_tag(const std::vector<core::Item>& items, const std::vector<std::string>& tags) {
    std::string unknown{};
    for (std::size_t tag{0U}; unknown.empty() && (tag < tags.size()); ++tag) {
        const bool known{std::any_of(items.begin(), items.end(),
                                     [&](const core::Item& item) noexcept { return item.has_tag(tags[tag]); })};
        if (!known) {
            unknown = tags[tag];
        }
    }
    return unknown;
}

std::vector<std::size_t> indexes_of_ids(const std::vector<core::Item>& items, const std::vector<std::string>& ids,
                                        std::string& missing) {
    missing.clear();
    std::vector<std::size_t> indexes{};
    for (std::size_t position{0U}; missing.empty() && (position < ids.size()); ++position) {
        std::size_t found{items.size()};
        for (std::size_t index{0U}; (found == items.size()) && (index < items.size()); ++index) {
            if (items[index].id == ids[position]) {
                found = index;
            }
        }
        if (found == items.size()) {
            missing = ids[position];
        } else if (std::find(indexes.begin(), indexes.end(), found) == indexes.end()) {
            indexes.push_back(found);
        } else {
            // The same item named twice (ids are deduplicated before, so only by a caller's list).
        }
    }
    return indexes;
}

std::vector<std::size_t> indexes_ticked(const std::vector<core::Item>& items, const std::vector<std::string>& checked,
                                        const std::vector<std::string>& unchecked) {
    std::vector<std::size_t> indexes{};
    for (std::size_t index{0U}; index < items.size(); ++index) {
        const core::Item& item{items[index]};
        bool ticked{item.checked_by_default};
        if (contains(checked, item.id)) {
            ticked = true;
        }
        if (contains(unchecked, item.id)) {
            ticked = false;
        }
        if (ticked) {
            indexes.push_back(index);
        }
    }
    return indexes;
}

std::vector<std::size_t> keep_on_device(const std::vector<std::size_t>& indexes,
                                        const std::vector<core::Measurement>& measurements,
                                        const std::uint64_t device) {
    std::vector<std::size_t> kept{};
    const std::size_t count{std::min(indexes.size(), measurements.size())};
    for (std::size_t position{0U}; position < count; ++position) {
        if ((device != 0U) && (measurements[position].device == device)) {
            kept.push_back(indexes[position]);
        }
    }
    return kept;
}

}  // namespace house::cli
