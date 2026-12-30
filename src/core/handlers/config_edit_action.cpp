#include "core/handlers/config_edit_action.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core/handlers/resolve.hpp"
#include "core/store/atomic_file.hpp"
#include "core/store/jsonc.hpp"
#include "core/text.hpp"

namespace house::core {

namespace {

constexpr std::size_t kMaxSettingsFile{std::size_t{8U} << 20U};
constexpr std::size_t kMaxDigits{18U};

[[nodiscard]] bool is_number(const std::string_view text) noexcept {
    bool valid{!text.empty() && (text.size() <= kMaxDigits)};
    for (const char character : text) {
        valid = valid && (character >= '0') && (character <= '9');
    }
    return valid;
}

[[nodiscard]] std::uint64_t number_of(const std::string_view text) noexcept {
    std::uint64_t value{0U};
    for (const char character : text) {
        value = (value * 10U) + static_cast<std::uint64_t>(character - '0');
    }
    return value;
}

[[nodiscard]] bool is_setting_key(const std::string& key) noexcept {
    return !key.empty() && (key.find_first_of("\"\\\n") == std::string::npos);
}

}  // namespace

takt::Status ConfigEditAction::validate(const Item& item) const {
    const Parameters& parameters{item.action.parameters};
    const std::vector<std::string>* const files{parameters.list("files")};
    const std::string* const key{parameters.text("key")};
    const std::string* const value{parameters.text("value")};
    const std::string* const when{parameters.text("when")};
    bool valid{(files != nullptr) && !files->empty() && (key != nullptr) && is_setting_key(*key) &&
               (value != nullptr) && (is_number(*value) || (*value == "true") || (*value == "false")) &&
               (when != nullptr) && ((*when == "missing") || (*when == "missing-or-greater")) &&
               (parameters.all().size() == 4U)};
    if (valid) {
        for (const std::string& file : *files) {
            valid = valid && is_item_path(file);
        }
    }
    // Comparing needs a number.
    valid = valid && ((*when != "missing-or-greater") || is_number(*value));
    return valid ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

Expected<ItemPlan> ConfigEditAction::plan(const Item& item, const EngineContext& context) const {
    ItemPlan plan{};
    plan.item_id = item.id;
    const Parameters& parameters{item.action.parameters};
    const std::vector<std::string>* const files{parameters.list("files")};
    const std::string* const key{parameters.text("key")};
    const std::string* const value{parameters.text("value")};
    const std::string* const when{parameters.text("when")};
    if ((files == nullptr) || (key == nullptr) || (value == nullptr) || (when == nullptr)) {
        return Expected<ItemPlan>::failure(takt::Status::kInvalidArgument);
    }
    // The settings files, resolved for the owner like an item's paths.
    Item settings{item};
    settings.paths = *files;
    settings.action.parameters = Parameters{};
    settings.keep_newest = 0U;
    const ResolvedPaths resolved{resolve_paths(settings, context)};
    for (const std::string& path : resolved.matches) {
        const Expected<std::string> text{read_small_file(path, kMaxSettingsFile)};
        if (!text.has_value()) {
            plan.skipped.push_back(Skipped{path, SkipReason::kError, std::string{tr("cannot be read (or is a link)")}});
            continue;
        }
        JsoncMember member{};
        if (!takt::is_ok(find_jsonc_member(text.value(), *key, member))) {
            plan.skipped.push_back(
                Skipped{path, SkipReason::kError, std::string{tr("is not a settings file Housewerk can read")}});
            continue;
        }
        bool needed{!member.found};
        if (member.found && (*when == "missing-or-greater")) {
            const std::string_view current{
                std::string_view{text.value()}.substr(member.value_begin, member.value_end - member.value_begin)};
            needed = !is_number(current) || (number_of(current) > number_of(*value));
        }
        if (needed) {
            plan.edits.push_back(PlannedEdit{path, *key, *value, item.name});
        }
    }
    return Expected<ItemPlan>::success(std::move(plan));
}

}  // namespace house::core
