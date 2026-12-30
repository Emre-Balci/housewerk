#include "features/explorer/explorer.hpp"

#include <algorithm>
#include <set>
#include <utility>

#include "core/guards/path_match.hpp"
#include "core/model/item_paths.hpp"
#include "platform/environment.hpp"
#include "platform/fs_tree.hpp"
#include "platform/fs_walk.hpp"
#include "platform/paths.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"

namespace house::explorer {

namespace {

constexpr std::size_t kMaxSwapsText{65536U};
constexpr std::size_t kMaxSwaps{64U};

/// Rank: bigger first; ties go to the name that sorts first, so results do not depend on directory order.
[[nodiscard]] bool better(const std::uint64_t left_bytes, const std::string& left_name, const std::uint64_t right_bytes,
                          const std::string& right_name) noexcept {
    return (left_bytes != right_bytes) ? (left_bytes > right_bytes) : (left_name < right_name);
}

/// Builds the size tree as the walk reports entries: one node under construction per open folder.
class TreeBuilder final : public platform::TreeVisitor {
public:
    TreeBuilder(const ExploreOptions& options, ExploreResult& result) noexcept : options_{&options}, result_{&result} {}

    void enter_folder(const platform::TreeEntry& folder, const std::size_t depth) override {
        static_cast<void>(depth);
        ExplorerNode node{};
        node.name = std::string{folder.name};
        node.own_bytes = folder.bytes;
        node.bytes = folder.bytes;
        path_.push_back(path_.empty() ? std::string{folder.name} : platform::join_path(path_.back(), folder.name));
        open_.push_back(std::move(node));
    }

    void leave_folder(const bool readable) override {
        ExplorerNode node{std::move(open_.back())};
        open_.pop_back();
        path_.pop_back();
        node.unreadable = !readable;
        std::sort(node.children.begin(), node.children.end(), [](const ExplorerNode& left, const ExplorerNode& right) {
            return better(left.bytes, left.name, right.bytes, right.name);
        });
        std::sort(node.large_files.begin(), node.large_files.end(),
                  [](const ExplorerFile& left, const ExplorerFile& right) {
                      return better(left.bytes, left.name, right.bytes, right.name);
                  });
        if (open_.empty()) {
            result_->root = std::move(node);
        } else {
            keep_folder(open_.back(), std::move(node));
        }
    }

    void file(const platform::TreeEntry& entry) override {
        ExplorerNode& parent{open_.back()};
        ++parent.files;
        if ((entry.kind == platform::EntryKind::kFile) && (entry.links > 1U) &&
            !linked_.insert(std::make_pair(entry.device, entry.inode)).second) {
            return;  // another link of a file already counted
        }
        if ((entry.kind == platform::EntryKind::kFile) && !options_->swap_files.empty()) {
            const std::string path{platform::join_path(path_.back(), entry.name)};
            if (std::find(options_->swap_files.begin(), options_->swap_files.end(), path) !=
                options_->swap_files.end()) {
                result_->references.push_back(Reference{path, ReferenceKind::kSwapFile, entry.bytes});
            }
        }
        parent.bytes += entry.bytes;
        parent.large_files.push_back(ExplorerFile{std::string{entry.name}, entry.bytes});
        if (parent.large_files.size() > top(options_->top_files)) {
            const auto worst{std::min_element(parent.large_files.begin(), parent.large_files.end(),
                                              [](const ExplorerFile& left, const ExplorerFile& right) {
                                                  return better(right.bytes, right.name, left.bytes, left.name);
                                              })};
            ++parent.other_file_count;
            parent.other_file_bytes += worst->bytes;
            *worst = std::move(parent.large_files.back());
            parent.large_files.pop_back();
        }
    }

    void not_entered(const platform::TreeEntry& folder, const platform::NotEntered reason) override {
        if (reason == platform::NotEntered::kMountPoint) {
            result_->references.push_back(
                Reference{platform::join_path(path_.back(), folder.name), ReferenceKind::kMountPoint, 0U});
            return;
        }
        ExplorerNode node{};
        node.name = std::string{folder.name};
        node.own_bytes = folder.bytes;
        node.bytes = folder.bytes;
        node.cut = true;
        keep_folder(open_.back(), std::move(node));
    }

private:
    [[nodiscard]] static std::size_t top(const std::size_t wanted) noexcept {
        return std::min(std::max(wanted, std::size_t{1U}), kMaxTop);
    }

    void keep_folder(ExplorerNode& parent, ExplorerNode&& child) {
        parent.bytes += child.bytes;
        parent.files += child.files;
        parent.folders += child.folders + 1U;
        parent.children.push_back(std::move(child));
        if (parent.children.size() > top(options_->top_folders)) {
            const auto worst{std::min_element(parent.children.begin(), parent.children.end(),
                                              [](const ExplorerNode& left, const ExplorerNode& right) {
                                                  return better(right.bytes, right.name, left.bytes, left.name);
                                              })};
            ++parent.other_folder_count;
            parent.other_folder_bytes += worst->bytes;
            *worst = std::move(parent.children.back());
            parent.children.pop_back();
        }
    }

    const ExploreOptions* options_;
    ExploreResult* result_;
    std::vector<ExplorerNode> open_;
    std::vector<std::string> path_;
    std::set<std::pair<std::uint64_t, std::uint64_t>> linked_;
};

/// Decodes the octal escapes the kernel writes for spaces and the like (\040).
[[nodiscard]] std::string unescape(const std::string_view text) {
    std::string out{};
    out.reserve(text.size());
    for (std::size_t index{0U}; index < text.size(); ++index) {
        const bool octal{(text[index] == '\\') && ((index + 3U) < text.size()) && (text[index + 1U] >= '0') &&
                         (text[index + 1U] <= '3') && (text[index + 2U] >= '0') && (text[index + 2U] <= '7') &&
                         (text[index + 3U] >= '0') && (text[index + 3U] <= '7')};
        if (octal) {
            const auto value{static_cast<unsigned>(((text[index + 1U] - '0') * 64) + ((text[index + 2U] - '0') * 8) +
                                                   (text[index + 3U] - '0'))};
            out += static_cast<char>(value);
            index += 3U;
        } else {
            out += text[index];
        }
    }
    return out;
}

/// @return the white-space separated fields of @p line.
[[nodiscard]] std::vector<std::string_view> fields_of(const std::string_view line) {
    std::vector<std::string_view> fields{};
    std::size_t start{0U};
    for (std::size_t index{0U}; index <= line.size(); ++index) {
        const bool space{(index == line.size()) || (line[index] == ' ') || (line[index] == '\t')};
        if (space) {
            if (index > start) {
                fields.push_back(line.substr(start, index - start));
            }
            start = index + 1U;
        }
    }
    return fields;
}

/// @return how @p item relates to the folder whose components are @p path, if it does.
[[nodiscard]] bool relate(const std::vector<std::string>& expanded_paths, const std::vector<std::string_view>& path,
                          Relation& relation, std::string& matched) {
    bool related{false};
    for (const std::string& expanded : expanded_paths) {
        std::vector<std::string_view> components{core::guards_detail::split_components(expanded)};
        // A `**` matches any depth: what is above it is all that can be compared.
        const auto deep{std::find(components.begin(), components.end(), std::string_view{"**"})};
        const bool open_ended{deep != components.end()};
        components.erase(deep, components.end());
        if (core::guards_detail::at_or_below(components, path)) {
            relation = Relation::kCovers;
            matched = expanded;
            related = true;
            break;
        }
        if (!related && (core::guards_detail::strictly_above(components, path) ||
                         (open_ended && components.size() >= path.size()))) {
            relation = Relation::kInside;
            matched = expanded;
            related = true;
        }
    }
    return related;
}

}  // namespace

std::string_view reference_kind_name(const ReferenceKind kind) noexcept {
    return (kind == ReferenceKind::kSwapFile) ? std::string_view{"swap-file"} : std::string_view{"mount-point"};
}

takt::Status explore(const std::string_view path, const ExploreOptions& options, ExploreResult& result) {
    result = ExploreResult{};
    TreeBuilder builder{options, result};
    platform::TreeWalkOptions walk{};
    walk.max_depth = options.max_depth;
    walk.cancel = options.cancel;
    walk.on_folder = options.on_folder;
    platform::TreeWalkStats stats{};
    const takt::Status status{platform::walk_tree(path, walk, builder, stats)};
    result.errors = stats.errors;
    result.cancelled = stats.cancelled;
    return status;
}

std::vector<std::string> parse_swaps(const std::string_view text) {
    std::vector<std::string> files{};
    std::size_t start{0U};
    // Each pass takes one line; the first is the header.
    for (std::size_t line_number{0U}; (start < text.size()) && (files.size() < kMaxSwaps); ++line_number) {
        const std::size_t end{std::min(text.find('\n', start), text.size())};
        const std::vector<std::string_view> fields{fields_of(text.substr(start, end - start))};
        if ((line_number > 0U) && (fields.size() >= 2U) && (fields[1U] == "file")) {
            files.push_back(unescape(fields[0U]));
        }
        start = end + 1U;
    }
    return files;
}

std::vector<std::string> read_swap_files() {
    std::string text(kMaxSwapsText, '\0');
    const takt::Result<std::size_t> read{
        takt::read_text_file("/proc/swaps", takt::Span<char>{text.data(), text.size()})};
    text.resize(read.value_or(0U));
    return parse_swaps(text);
}

std::vector<CatalogMatch> catalog_matches(const std::string_view path, const std::vector<core::Item>& items,
                                          const std::vector<core::TargetUser>& users, const std::size_t limit) {
    std::vector<CatalogMatch> matches{};
    const std::vector<std::string_view> components{core::guards_detail::split_components(path)};
    for (const core::Item& item : items) {
        if (matches.size() >= limit) {
            break;
        }
        Relation relation{Relation::kCovers};
        std::string matched{};
        if (relate(core::expanded_item_paths(item, users), components, relation, matched)) {
            matches.push_back(CatalogMatch{item.id, item.name, relation, std::move(matched)});
        }
    }
    return matches;
}

bool present(const CatalogMatch& match) {
    const bool wildcard{match.item_path.find_first_of("*?[") != std::string::npos};
    return wildcard || platform::modification_time(match.item_path).has_value();
}

}  // namespace house::explorer
