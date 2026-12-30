#include "core/model/item_builder.hpp"

#include <utility>

namespace house::core {

ItemBuilder::ItemBuilder(std::string id, std::string name, const Group group) {
    item_.id = std::move(id);
    item_.name = std::move(name);
    item_.group = group;
    item_.scope = default_scope(group);
    if (group == Group::kReference) {
        item_.action.id = kNoAction;
    }
}

ItemBuilder& ItemBuilder::description(std::string text) {
    item_.description = std::move(text);
    return *this;
}

ItemBuilder& ItemBuilder::tag(std::string tag) {
    item_.tags.push_back(std::move(tag));
    return *this;
}

ItemBuilder& ItemBuilder::system_scope() noexcept {
    item_.scope = Scope::kSystem;
    return *this;
}

ItemBuilder& ItemBuilder::owned_by(ItemOwner owner) {
    item_.scope = Scope::kUser;
    item_.id += '@';
    item_.id += owner.user;
    item_.owner = std::move(owner);
    item_.has_owner = true;
    return *this;
}

ItemBuilder& ItemBuilder::action(std::string id) {
    item_.action.id = std::move(id);
    return *this;
}

ItemBuilder& ItemBuilder::action_parameter(std::string key, std::string value) {
    item_.action.parameters.set(std::move(key), std::move(value));
    return *this;
}

ItemBuilder& ItemBuilder::action_list(std::string key, std::vector<std::string> values) {
    item_.action.parameters.set_list(std::move(key), std::move(values));
    return *this;
}

ItemBuilder& ItemBuilder::probe(std::string id) {
    item_.probe.id = std::move(id);
    return *this;
}

ItemBuilder& ItemBuilder::probe_parameter(std::string key, std::string value) {
    item_.probe.parameters.set(std::move(key), std::move(value));
    return *this;
}

ItemBuilder& ItemBuilder::probe_list(std::string key, std::vector<std::string> values) {
    item_.probe.parameters.set_list(std::move(key), std::move(values));
    return *this;
}

ItemBuilder& ItemBuilder::path(std::string path) {
    item_.paths.push_back(std::move(path));
    return *this;
}

ItemBuilder& ItemBuilder::min_age_days(const std::uint32_t days) noexcept {
    item_.min_age_days = days;
    return *this;
}

ItemBuilder& ItemBuilder::keep_newest(const std::uint32_t count) noexcept {
    item_.keep_newest = count;
    return *this;
}

ItemBuilder& ItemBuilder::guard_process(std::string program) {
    item_.guard_process.push_back(std::move(program));
    return *this;
}

ItemBuilder& ItemBuilder::checked_by_default(const bool checked) noexcept {
    item_.checked_by_default = checked;
    return *this;
}

ItemBuilder& ItemBuilder::trash_first() noexcept {
    item_.recyclable = true;
    item_.trash_first = true;
    return *this;
}

ItemBuilder& ItemBuilder::recyclable(const bool recyclable) noexcept {
    item_.recyclable = recyclable;
    return *this;
}

ItemBuilder& ItemBuilder::count_in_total(const bool count) noexcept {
    item_.count_in_total = count;
    return *this;
}

ItemBuilder& ItemBuilder::needs_restart_check(const bool check) noexcept {
    item_.needs_restart_check = check;
    return *this;
}

Item ItemBuilder::take() noexcept {
    return std::move(item_);
}

}  // namespace house::core
