#include "core/catalog/catalog.hpp"

#include <cstddef>
#include <set>
#include <utility>

#include "core/guards/guards.hpp"
#include "core/guards/path_match.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"
#include "platform/expected.hpp"
#include "platform/paths.hpp"

namespace house::core {

namespace {

/// The first wildcard of a custom path must be at least at this component (0-based): "/a/b/*" is the lowest allowed.
constexpr std::size_t kMinWildcardComponent{2U};

[[nodiscard]] bool is_custom_group(const Group group) noexcept {
    return (group == Group::kSafe) || (group == Group::kDeveloper) || (group == Group::kPersonal);
}

[[nodiscard]] RootAction root_action_of(const Item& item) noexcept {
    return (item.action.id == "delete-contents") ? RootAction::kDeleteContents : RootAction::kDelete;
}

/// @return the index of the first component with a wildcard (or `**`), or the number of components when none has.
[[nodiscard]] std::size_t first_wildcard(const std::vector<std::string_view>& components) {
    std::size_t index{0U};
    while ((index < components.size()) && !platform::has_wildcard(components[index]) && (components[index] != "**")) {
        ++index;
    }
    return index;
}

[[nodiscard]] takt::Status check_one_custom_path(const std::string& written, const Item& item,
                                                 const platform::UserEnvironment& environment, const Guards* guards,
                                                 std::string& problem) {
    const Expected<std::string> expanded{platform::expand_path(written, environment)};
    if (!expanded.has_value()) {
        problem = fill(tr("the path \"{0}\" is not absolute, or uses a variable that is not set"), {written});
        return takt::Status::kInvalidArgument;
    }
    const Expected<std::string> normalized{platform::normalize_path(expanded.value())};
    if (!normalized.has_value()) {
        problem = fill(tr("the path \"{0}\" has a .. component"), {written});
        return takt::Status::kInvalidArgument;
    }
    const std::string& path{normalized.value()};
    const std::vector<std::string_view> components{guards_detail::split_components(path)};
    const std::size_t wildcard{first_wildcard(components)};
    const std::size_t home_depth{guards_detail::split_components(environment.home).size()};
    takt::Status status{takt::Status::kOk};
    if (wildcard < components.size()) {
        if (wildcard < kMinWildcardComponent) {
            problem = fill(tr("the path \"{0}\" has a wildcard less than three levels below /"), {written});
            status = takt::Status::kInvalidArgument;
        } else if (platform::is_inside(path, environment.home) && (wildcard == home_depth)) {
            problem = fill(tr("the path \"{0}\" has a wildcard directly in the home folder"), {written});
            status = takt::Status::kInvalidArgument;
        } else {
            // The guards check each match when the item is planned.
        }
    } else if (guards != nullptr) {
        const GuardDecision decision{guards->check_path(path, root_action_of(item))};
        if (!decision.allowed) {
            problem = fill(tr("the path \"{0}\" is refused: {1}"), {written, decision.detail});
            status = takt::Status::kInvalidArgument;
        }
    } else {
        // Checked by the guards when planned.
    }
    return status;
}

}  // namespace

takt::Status validate_item(const Item& item, const Registries& registries, std::string& problem) {
    takt::Status status{check_item_shape(item)};
    if (!takt::is_ok(status)) {
        problem = std::string{tr("not a valid item (id, name, handlers, tags or owner)")};
        return status;
    }
    const ProbeHandler* const probe{registries.probes.find(item.probe.id)};
    if (probe == nullptr) {
        problem = fill(tr("unknown probe \"{0}\""), {item.probe.id});
        return takt::Status::kInvalidArgument;
    }
    if (!takt::is_ok(probe->validate(item))) {
        problem = fill(tr("the probe \"{0}\" refuses the item"), {item.probe.id});
        return takt::Status::kInvalidArgument;
    }
    if (item.action.id != kNoAction) {
        const ActionHandler* const action{registries.actions.find(item.action.id)};
        if (action == nullptr) {
            problem = fill(tr("unknown action \"{0}\""), {item.action.id});
            status = takt::Status::kInvalidArgument;
        } else if (!takt::is_ok(action->validate(item))) {
            problem = fill(tr("the action \"{0}\" refuses the item"), {item.action.id});
            status = takt::Status::kInvalidArgument;
        } else {
            // Valid.
        }
    }
    return status;
}

takt::Status check_custom_item(const Item& item, std::string& problem) {
    takt::Status status{takt::Status::kInvalidArgument};
    if (item.id.compare(0U, kCustomIdPrefix.size(), kCustomIdPrefix) != 0) {
        problem = std::string{tr("a custom item's id starts with \"custom.\"")};
    } else if (!is_custom_group(item.group)) {
        problem = std::string{tr("a custom item is in the group safe, developer or personal")};
    } else if (item.scope != Scope::kUser) {
        problem = std::string{tr("a custom item has the scope user")};
    } else if (((item.action.id != "delete") && (item.action.id != "delete-contents")) ||
               !item.action.parameters.all().empty()) {
        problem = std::string{tr("a custom item's action is delete or delete-contents, without parameters")};
    } else if ((item.probe.id != "size") || !item.probe.parameters.all().empty()) {
        problem = std::string{tr("a custom item's probe is size")};
    } else if (item.paths.empty()) {
        problem = std::string{tr("a custom item has at least one path")};
    } else {
        status = takt::Status::kOk;
        for (const std::string& path : item.paths) {
            if (path.empty() || ((path.front() != '/') && (path.front() != '~') && (path.front() != '$'))) {
                problem = fill(tr("the path \"{0}\" is not absolute (start it with /, ~ or a variable)"), {path});
                status = takt::Status::kInvalidArgument;
                break;
            }
        }
    }
    return status;
}

takt::Status check_custom_paths(const Item& item, const platform::UserEnvironment& environment,
                                const Guards* const guards, std::string& problem) {
    takt::Status status{takt::Status::kOk};
    for (const std::string& path : item.paths) {
        status = check_one_custom_path(path, item, environment, guards, problem);
        if (!takt::is_ok(status)) {
            break;
        }
    }
    return status;
}

takt::Status load_templates(const std::string_view json, const std::string_view source, const bool custom,
                            const Registries& registries, ItemTemplates& templates, std::vector<LoadIssue>& issues) {
    std::vector<Item> parsed{};
    const takt::Status status{parse_items(json, source, parsed, issues)};
    templates.source = source;
    templates.custom = custom;
    std::set<std::string, std::less<>> seen{};
    for (Item& item : parsed) {
        std::string problem{};
        takt::Status valid{validate_item(item, registries, problem)};
        if (takt::is_ok(valid) && custom) {
            valid = check_custom_item(item, problem);
        }
        if (takt::is_ok(valid) && (seen.find(item.id) != seen.end())) {
            problem = std::string{tr("the id is used twice in this file")};
            valid = takt::Status::kInvalidArgument;
        }
        if (takt::is_ok(valid)) {
            seen.insert(item.id);
            templates.items.push_back(std::move(item));
        } else {
            issues.push_back(LoadIssue{std::string{source}, item.id, problem});
        }
    }
    return status;
}

std::vector<Item> instantiate_items(const ItemTemplates& templates, const CatalogContext& context,
                                    std::vector<LoadIssue>& issues) {
    std::vector<Item> items{};
    for (const Item& item : templates.items) {
        if (item.scope == Scope::kSystem) {
            items.push_back(item);
            continue;
        }
        for (const TargetUser& user : context.users) {
            if (templates.only_owner && (user.account.uid != templates.owner_uid)) {
                continue;
            }
            std::string problem{};
            if (templates.custom && !takt::is_ok(check_custom_paths(item, user.environment, context.guards, problem))) {
                issues.push_back(LoadIssue{templates.source, item.id + "@" + user.account.name, problem});
                continue;
            }
            ItemOwner owner{};
            owner.user = user.account.name;
            owner.uid = user.account.uid;
            owner.gid = user.account.gid;
            owner.home = user.environment.home;
            Item instance{item};
            instance.id += '@';
            instance.id += owner.user;
            instance.owner = std::move(owner);
            instance.has_owner = true;
            if (templates.custom) {
                instance.name += " (custom)";
            }
            items.push_back(std::move(instance));
        }
    }
    return items;
}

TemplateProvider::TemplateProvider(std::string id, ItemTemplates templates)
    : id_{std::move(id)}, templates_{std::move(templates)} {}

void TemplateProvider::provide(const CatalogContext& context, ItemSink& sink) const {
    std::vector<LoadIssue> issues{};
    std::vector<Item> items{instantiate_items(templates_, context, issues)};
    for (Item& item : items) {
        sink.add(std::move(item));
    }
    for (LoadIssue& issue : issues) {
        sink.report(std::move(issue.item_id), std::move(issue.message));
    }
}

std::vector<std::string> duplicate_ids(const std::vector<Item>& items) {
    std::set<std::string, std::less<>> seen{};
    std::set<std::string, std::less<>> repeated{};
    for (const Item& item : items) {
        if (!seen.insert(item.id).second) {
            repeated.insert(item.id);
        }
    }
    return std::vector<std::string>{repeated.begin(), repeated.end()};
}

}  // namespace house::core
