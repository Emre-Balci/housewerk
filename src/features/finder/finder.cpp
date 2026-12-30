#include "features/finder/finder.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "platform/fs_tree.hpp"

namespace house::finder {

namespace {

constexpr std::int64_t kSecondsPerDay{86400};
/// Distinct contents told apart among files of one size and sample: more are left uncompared (counted as skipped).
constexpr std::size_t kMaxClasses{16U};
/// Files of one size and sample compared: a bound on the comparisons of one group.
constexpr std::size_t kMaxGroupFiles{256U};

struct UserFolder final {
    const char* variable;
    const char* fallback;
};
constexpr std::array<UserFolder, 6U> kUserFolders{{{"XDG_DOWNLOAD_DIR", "Downloads"},
                                                   {"XDG_DOCUMENTS_DIR", "Documents"},
                                                   {"XDG_PICTURES_DIR", "Pictures"},
                                                   {"XDG_VIDEOS_DIR", "Videos"},
                                                   {"XDG_MUSIC_DIR", "Music"},
                                                   {"XDG_DESKTOP_DIR", "Desktop"}}};

[[nodiscard]] bool cancelled(const FindOptions& options) noexcept {
    return (options.cancel != nullptr) && options.cancel->load(std::memory_order_relaxed);
}

/// @return the smallest size any of the chosen lists takes.
[[nodiscard]] std::uint64_t smallest_of(const FindOptions& options) noexcept {
    const std::uint64_t small{(options.duplicates || options.old) ? options.min_bytes : options.large_bytes};
    return options.large ? std::min(small, options.large_bytes) : small;
}

/// Collects the regular files worth a look while the walk goes through one folder.
class Collector final : public platform::TreeVisitor {
public:
    Collector(const FindOptions& options, std::set<std::pair<std::uint64_t, std::uint64_t>>& seen,
              std::vector<FoundFile>& found, FindResult& result)
        : options_{&options}, seen_{&seen}, found_{&found}, result_{&result}, smallest_{smallest_of(options)} {}

    void enter_folder(const platform::TreeEntry& folder, const std::size_t depth) override {
        const bool hidden{(depth > 0U) && !options_->hidden && !folder.name.empty() && (folder.name.front() == '.')};
        if (paths_.empty()) {
            paths_.emplace_back(folder.name);
            hidden_.push_back(false);
        } else {
            paths_.push_back(paths_.back() + "/" + std::string{folder.name});
            hidden_.push_back(hidden_.back() || hidden);
        }
    }

    void leave_folder(const bool readable) override {
        if (!readable) {
            ++result_->errors;
        }
        if (!paths_.empty()) {
            paths_.pop_back();
            hidden_.pop_back();
        }
    }

    void file(const platform::TreeEntry& entry) override {
        if ((entry.kind != platform::EntryKind::kFile) || !S_ISREG(entry.mode) || paths_.empty() || hidden_.back()) {
            return;
        }
        if (!options_->hidden && !entry.name.empty() && (entry.name.front() == '.')) {
            return;
        }
        if (!seen_->emplace(entry.device, entry.inode).second) {
            return;  // a hard link or a folder searched twice: counted once
        }
        ++result_->files;
        result_->bytes += entry.bytes;
        if (entry.size < smallest_) {
            return;
        }
        FoundFile file{};
        file.path = paths_.back() + "/" + std::string{entry.name};
        file.bytes = entry.bytes;
        file.mtime = entry.mtime;
        file.links = entry.links;
        file.identity = platform::FileIdentity{entry.device, entry.inode, entry.size};
        found_->push_back(std::move(file));
    }

    void not_entered(const platform::TreeEntry& /*folder*/, const platform::NotEntered /*reason*/) override {
        // Another file system or too deep: not searched (the walk's rules).
    }

private:
    const FindOptions* options_;
    std::set<std::pair<std::uint64_t, std::uint64_t>>* seen_;
    std::vector<FoundFile>* found_;
    FindResult* result_;
    std::uint64_t smallest_{0U};
    std::vector<std::string> paths_;
    std::vector<bool> hidden_;
};

[[nodiscard]] bool bigger_first(const FoundFile& a, const FoundFile& b) {
    if (a.identity.size != b.identity.size) {
        return a.identity.size > b.identity.size;
    }
    return a.path < b.path;
}

enum class Placement : std::uint8_t { kPlaced, kNew, kUnreadable };

/// Puts @p file in the first of @p classes whose contents it has.
[[nodiscard]] Placement place(const FoundFile* const file, std::vector<std::vector<const FoundFile*>>& classes,
                              const FindOptions& options) {
    for (std::vector<const FoundFile*>& alike : classes) {
        const FoundFile* const first{alike.front()};
        const takt::Result<bool> same{
            platform::same_contents(first->path, first->identity, file->path, file->identity, options.cancel)};
        if (!same.has_value()) {
            // Cancelled: the caller's loop stops; otherwise one of the two could not be read.
            return (same.status() == takt::Status::kInterrupted) ? Placement::kNew : Placement::kUnreadable;
        }
        if (same.value()) {
            alike.push_back(file);
            return Placement::kPlaced;
        }
    }
    return Placement::kNew;
}

/// @return the set of @p alike: the copy to keep first, then the others by path.
[[nodiscard]] DuplicateSet make_set(const std::vector<const FoundFile*>& alike) {
    DuplicateSet set{};
    for (const FoundFile* const file : alike) {
        set.copies.push_back(*file);
    }
    const std::size_t keep{keeper_index(set.copies)};
    std::swap(set.copies[0U], set.copies[keep]);
    std::sort(set.copies.begin() + 1, set.copies.end(),
              [](const FoundFile& a, const FoundFile& b) { return a.path < b.path; });
    for (std::size_t index{1U}; index < set.copies.size(); ++index) {
        set.reclaimable += set.copies[index].bytes;
    }
    return set;
}

/// Splits @p group (files of one size and sample) into sets of equal contents; adds the sets of two or more.
void split_by_contents(const std::vector<const FoundFile*>& group, const FindOptions& options, FindResult& result,
                       std::vector<DuplicateSet>& sets) {
    std::vector<std::vector<const FoundFile*>> classes{};
    for (std::size_t index{0U}; (index < group.size()) && !cancelled(options); ++index) {
        if (index >= kMaxGroupFiles) {
            result.skipped += group.size() - index;
            break;
        }
        const FoundFile* const file{group[index]};
        const Placement placement{place(file, classes, options)};
        const bool placed{placement == Placement::kPlaced};
        const bool unreadable{placement == Placement::kUnreadable};
        if (unreadable) {
            ++result.errors;
        } else if (!placed && (classes.size() < kMaxClasses)) {
            classes.push_back({file});
        } else if (!placed) {
            ++result.skipped;
        } else {
            // Placed in a set.
        }
    }
    for (const std::vector<const FoundFile*>& alike : classes) {
        if (alike.size() >= 2U) {
            sets.push_back(make_set(alike));
        }
    }
}

[[nodiscard]] std::vector<DuplicateSet> find_duplicates(const std::vector<FoundFile>& found, const FindOptions& options,
                                                        FindResult& result) {
    std::map<std::uint64_t, std::vector<const FoundFile*>> by_size{};
    for (const FoundFile& file : found) {
        if (file.identity.size >= options.min_bytes) {
            by_size[file.identity.size].push_back(&file);
        }
    }
    std::vector<DuplicateSet> sets{};
    for (const auto& size_group : by_size) {
        if ((size_group.second.size() < 2U) || cancelled(options)) {
            continue;
        }
        std::map<std::uint64_t, std::vector<const FoundFile*>> by_sample{};
        for (const FoundFile* const file : size_group.second) {
            const takt::Result<std::uint64_t> sample{platform::sample_hash(file->path, file->identity)};
            if (sample.has_value()) {
                by_sample[sample.value()].push_back(file);
            } else {
                ++result.errors;
            }
        }
        for (const auto& sample_group : by_sample) {
            if (sample_group.second.size() >= 2U) {
                split_by_contents(sample_group.second, options, result, sets);
            }
        }
    }
    return sets;
}

}  // namespace

std::vector<std::string> default_folders(const platform::UserEnvironment& environment) {
    std::vector<std::string> folders{};
    for (const UserFolder& folder : kUserFolders) {
        const auto found{environment.variables.find(folder.variable)};
        const std::string path{(found != environment.variables.end()) ? found->second
                                                                      : (environment.home + "/" + folder.fallback)};
        if (!path.empty() && (path != environment.home) &&
            (std::find(folders.begin(), folders.end(), path) == folders.end())) {
            folders.push_back(path);
        }
    }
    return folders;
}

std::size_t keeper_index(const std::vector<FoundFile>& copies) {
    std::size_t keep{0U};
    for (std::size_t index{1U}; index < copies.size(); ++index) {
        const FoundFile& candidate{copies[index]};
        const FoundFile& current{copies[keep]};
        const bool older{candidate.mtime < current.mtime};
        const bool same_age{candidate.mtime == current.mtime};
        const bool shorter{candidate.path.size() < current.path.size()};
        const bool same_length{candidate.path.size() == current.path.size()};
        if (older || (same_age && shorter) || (same_age && same_length && (candidate.path < current.path))) {
            keep = index;
        }
    }
    return keep;
}

FindResult find_files(const FindOptions& options) {
    FindResult result{};
    std::set<std::pair<std::uint64_t, std::uint64_t>> seen{};
    std::vector<FoundFile> found{};
    for (const std::string& folder : options.folders) {
        if (cancelled(options)) {
            break;
        }
        Collector collector{options, seen, found, result};
        platform::TreeWalkOptions walk{};
        walk.max_depth = options.max_depth;
        walk.cancel = options.cancel;
        platform::TreeWalkStats stats{};
        const takt::Status status{platform::walk_tree(folder, walk, collector, stats)};
        if (takt::is_ok(status)) {
            result.folders.push_back(folder);
            result.errors += stats.errors;
        } else if (status != takt::Status::kInterrupted) {
            result.missing.push_back(folder);
        } else {
            // Cancelled: said below.
        }
    }
    const std::int64_t old_before{options.now - (static_cast<std::int64_t>(options.old_days) * kSecondsPerDay)};
    for (const FoundFile& file : found) {
        if (options.large && (file.identity.size >= options.large_bytes)) {
            result.large.push_back(file);
        }
        if (options.old && (file.identity.size >= options.min_bytes) && (file.mtime < old_before)) {
            result.old.push_back(file);
        }
    }
    std::sort(result.large.begin(), result.large.end(), bigger_first);
    std::sort(result.old.begin(), result.old.end(), bigger_first);
    result.large_total = result.large.size();
    result.old_total = result.old.size();
    result.large.resize(std::min(result.large.size(), options.top));
    result.old.resize(std::min(result.old.size(), options.top));
    if (options.duplicates && !cancelled(options)) {
        result.duplicates = find_duplicates(found, options, result);
        std::sort(result.duplicates.begin(), result.duplicates.end(), [](const DuplicateSet& a, const DuplicateSet& b) {
            if (a.reclaimable != b.reclaimable) {
                return a.reclaimable > b.reclaimable;
            }
            return a.copies.front().path < b.copies.front().path;
        });
        result.duplicate_total = result.duplicates.size();
        for (const DuplicateSet& set : result.duplicates) {
            result.reclaimable += set.reclaimable;
        }
        result.duplicates.resize(std::min(result.duplicates.size(), options.top));
    }
    result.cancelled = cancelled(options);
    return result;
}

}  // namespace house::finder
