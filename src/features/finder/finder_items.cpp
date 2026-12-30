#include "features/finder/finder_items.hpp"

#include <sys/stat.h>

#include <array>
#include <cstdio>
#include <memory>
#include <set>
#include <utility>

#include "core/clock.hpp"
#include "core/format.hpp"
#include "core/handlers/resolve.hpp"
#include "core/model/item_builder.hpp"
#include "core/store/locations.hpp"
#include "core/store/settings.hpp"
#include "core/text.hpp"
#include "features/finder/finder_format.hpp"
#include "platform/fs_compare.hpp"
#include "platform/paths.hpp"

namespace house::finder {

namespace {

constexpr std::uint64_t kFnvOffset{14695981039346656037ULL};
constexpr std::uint64_t kFnvPrime{1099511628211ULL};
constexpr std::uint64_t kBlockBytes{512U};
constexpr std::size_t kMaxCopies{256U};

/// The sentence every finder item ends with: where its files go, and what that frees.
constexpr const char* kTrashNote{
    "It goes to the trash, which frees no space until the trash is emptied (`clean --no-trash` deletes for good). "
    "Found by Housewerk's file finder; look before you tick: only you know whether you still need it."};

/// @return false for a path a pattern would read as wildcards or variables: it could not be named safely.
[[nodiscard]] bool plain_path(const std::string_view path) noexcept {
    return !path.empty() && (path.front() == '/') && !platform::has_wildcard(path) &&
           (path.find('$') == std::string_view::npos) && (path.find('\\') == std::string_view::npos);
}

[[nodiscard]] std::string base_name(const std::string& path) {
    const std::size_t slash{path.rfind('/')};
    return (slash == std::string::npos) ? path : path.substr(slash + 1U);
}

[[nodiscard]] std::string links_note(const FoundFile& file) {
    return (file.links > 1U) ? std::string{" It has other hard links, so deleting this name alone frees nothing."}
                             : std::string{};
}

[[nodiscard]] core::Item file_item(const FoundFile& file, const std::string_view kind, const std::string& name,
                                   const std::string& what, const core::ItemOwner& owner) {
    core::ItemBuilder builder{"personal.finder." + std::string{kind} + "." + path_key(file.path),
                              name + ": " + base_name(file.path), core::Group::kPersonal};
    builder
        .description(what + " " + file.path + " (" + core::format_bytes(file.identity.size) + ", changed " +
                     day_of(file.mtime) + ")." + links_note(file) + " " + kTrashNote)
        .tag("finder")
        .action("delete")
        .probe("size")
        .path(file.path)
        .checked_by_default(false)
        .count_in_total(false)
        .trash_first();
    return builder.owned_by(owner).take();
}

[[nodiscard]] core::Item set_item(const DuplicateSet& set, const std::vector<const FoundFile*>& copies,
                                  const core::ItemOwner& owner) {
    const FoundFile& keep{set.copies.front()};
    core::ItemBuilder builder{"personal.finder.duplicates." + path_key(keep.path),
                              "Duplicate copies: " + base_name(keep.path), core::Group::kPersonal};
    std::string listed{};
    for (const FoundFile* const copy : copies) {
        listed += listed.empty() ? copy->path : ", " + copy->path;
        builder.path(copy->path);
    }
    builder
        .description(std::to_string(copies.size()) + " copies with the same contents as " + keep.path + " (" +
                     core::format_bytes(keep.identity.size) + " each), which is kept because it is the oldest: " +
                     listed + ". Each copy is compared with the kept file again before it is removed. " + kTrashNote)
        .tag("finder")
        .tag("duplicates")
        .action(std::string{kRemoveCopiesAction})
        .action_parameter("keep", keep.path)
        .probe("size")
        .checked_by_default(false)
        .count_in_total(false)
        .trash_first();
    return builder.owned_by(owner).take();
}

/// A file as identify_path's caller needs it: a regular file, with what the comparison checks.
struct RegularFile final {
    bool found{false};
    platform::FileIdentity identity;
    std::uint64_t bytes{0U};
};

[[nodiscard]] RegularFile regular_file(const std::string& path) noexcept {
    struct stat info{};
    RegularFile file{};
    if ((::lstat(path.c_str(), &info) == 0) && S_ISREG(info.st_mode)) {
        file.found = true;
        file.identity =
            platform::FileIdentity{static_cast<std::uint64_t>(info.st_dev), static_cast<std::uint64_t>(info.st_ino),
                                   static_cast<std::uint64_t>(info.st_size)};
        file.bytes = static_cast<std::uint64_t>(info.st_blocks) * kBlockBytes;
    }
    return file;
}

[[nodiscard]] core::Skipped skipped(std::string path, const core::SkipReason reason, std::string detail) {
    core::Skipped skip{};
    skip.path = std::move(path);
    skip.reason = reason;
    skip.detail = std::move(detail);
    return skip;
}

/// Plans one copy of a set against the kept file. @return kInterrupted when cancelled; kOk otherwise (planned or
///         skipped).
[[nodiscard]] takt::Status plan_copy(std::string copy, const std::string& keep_path, const RegularFile& keep,
                                     const core::EngineContext& context, core::ItemPlan& plan) {
    const RegularFile file{regular_file(copy)};
    if (!file.found) {
        plan.skipped.push_back(
            skipped(std::move(copy), core::SkipReason::kGone, std::string{core::tr("no longer a regular file")}));
        return takt::Status::kOk;
    }
    if ((file.identity.device == keep.identity.device) && (file.identity.inode == keep.identity.inode)) {
        plan.skipped.push_back(skipped(std::move(copy), core::SkipReason::kNotPermitted,
                                       std::string{core::tr("it is the copy that is kept")}));
        return takt::Status::kOk;
    }
    const takt::Result<bool> same{
        platform::same_contents(keep_path, keep.identity, copy, file.identity, context.cancel)};
    if (same.status() == takt::Status::kInterrupted) {
        return takt::Status::kInterrupted;
    }
    if (!same.has_value() || !same.value()) {
        plan.skipped.push_back(skipped(std::move(copy), core::SkipReason::kGone,
                                       std::string{core::tr("no longer the same as the copy that is kept")}));
        return takt::Status::kOk;
    }
    core::PlannedRoot root{};
    root.path = std::move(copy);
    root.action = core::RootAction::kDelete;
    root.bytes = file.bytes;
    root.files = 1U;
    plan.roots.push_back(std::move(root));
    return takt::Status::kOk;
}

}  // namespace

std::string path_key(const std::string_view path) {
    std::uint64_t hash{kFnvOffset};
    for (const char byte : path) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(byte));
        hash *= kFnvPrime;
    }
    std::array<char, 17U> text{};
    static_cast<void>(std::snprintf(text.data(), text.size(), "%016llx", static_cast<unsigned long long>(hash)));
    return std::string{text.data()};
}

std::vector<core::Item> make_items(const FindResult& result, const core::ItemOwner& owner) {
    std::set<std::string> in_sets{};
    for (const DuplicateSet& set : result.duplicates) {
        for (const FoundFile& file : set.copies) {
            in_sets.insert(file.path);
        }
    }
    std::vector<core::Item> items{};
    std::set<std::string> large{};
    for (const FoundFile& file : result.large) {
        if (plain_path(file.path) && (in_sets.count(file.path) == 0U)) {
            items.push_back(file_item(file, "large", "Large file", "A large file in your folders:", owner));
            large.insert(file.path);
        }
    }
    for (const FoundFile& file : result.old) {
        if (plain_path(file.path) && (in_sets.count(file.path) == 0U) && (large.count(file.path) == 0U)) {
            items.push_back(
                file_item(file, "old", "Old file", "A file in your folders that has not changed for long:", owner));
        }
    }
    for (const DuplicateSet& set : result.duplicates) {
        std::vector<const FoundFile*> copies{};
        for (std::size_t index{1U}; index < set.copies.size(); ++index) {
            if (plain_path(set.copies[index].path)) {
                copies.push_back(&set.copies[index]);
            }
        }
        if (!copies.empty() && plain_path(set.copies.front().path)) {
            items.push_back(set_item(set, copies, owner));
        }
    }
    return items;
}

takt::Status RemoveCopiesAction::validate(const core::Item& item) const {
    const core::Parameters& parameters{item.action.parameters};
    const std::string* const keep{parameters.text("keep")};
    bool valid{(keep != nullptr) && (parameters.all().size() == 1U) && !item.paths.empty() &&
               (item.paths.size() <= kMaxCopies)};
    if (valid) {
        const Expected<std::string> normalized{platform::normalize_path(*keep)};
        valid = normalized.has_value() && (normalized.value() == *keep);
    }
    for (const std::string& path : item.paths) {
        valid = valid && plain_path(path) && (keep != nullptr) && (path != *keep);
    }
    return valid ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

Expected<core::ItemPlan> RemoveCopiesAction::plan(const core::Item& item, const core::EngineContext& context) const {
    core::ItemPlan plan{};
    plan.item_id = item.id;
    const std::string* const keep_path{item.action.parameters.text("keep")};
    if (keep_path == nullptr) {
        return Expected<core::ItemPlan>::failure(takt::Status::kInvalidArgument);
    }
    const RegularFile keep{regular_file(*keep_path)};
    if (!keep.found) {
        // Without the copy to keep, removing the others could remove the last one.
        plan.skipped.push_back(skipped(*keep_path, core::SkipReason::kGone,
                                       std::string{core::tr("the copy to keep is gone, so no copy is removed")}));
        return Expected<core::ItemPlan>::success(std::move(plan));
    }
    core::ResolvedPaths resolved{core::resolve_paths(item, context)};
    plan.skipped = std::move(resolved.skipped);
    for (std::string& copy : resolved.matches) {
        if (context.cancelled() ||
            (plan_copy(std::move(copy), *keep_path, keep, context, plan) == takt::Status::kInterrupted)) {
            return Expected<core::ItemPlan>::failure(takt::Status::kInterrupted);
        }
    }
    return Expected<core::ItemPlan>::success(std::move(plan));
}

void FinderProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    for (const core::TargetUser& user : context.users) {
        // The user's own choice, from their own settings file (as root too: as their exclusions are read).
        const Expected<core::Settings> settings{
            core::load_settings(core::user_locations(user.environment).settings_file)};
        if (!settings.has_value() || !settings.value().finder_items) {
            continue;
        }
        FindOptions options{};
        options.folders = default_folders(user.environment);
        options.now = core::wall_now();
        const FindResult result{find_files(options)};
        core::ItemOwner owner{};
        owner.user = user.account.name;
        owner.uid = user.account.uid;
        owner.gid = user.account.gid;
        owner.home = user.environment.home;
        for (core::Item& item : make_items(result, owner)) {
            sink.add(std::move(item));
        }
    }
}

}  // namespace house::finder

namespace house::core {

takt::Status register_finder_extensions(Registries& registries) noexcept {
    takt::Status status{registries.actions.add(std::make_unique<finder::RemoveCopiesAction>())};
    if (takt::is_ok(status)) {
        status = registries.providers.add(std::make_unique<finder::FinderProvider>());
    }
    return status;
}

}  // namespace house::core
