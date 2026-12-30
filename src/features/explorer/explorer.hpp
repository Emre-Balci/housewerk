/// @file explorer.hpp
/// @brief The space explorer (docs/FEATURES.md, 4): what fills a folder, as a size tree. Per folder it keeps the
///        totals, its largest child folders and largest files, and sums the rest as "other", so memory stays small
///        however many files there are. Reads only; nothing here deletes.
///
/// The walk is platform::walk_tree: links are not followed, other file systems are not entered but reported as
/// reference rows ("mount point, not counted"), and swap files are reported too (counted: they use the space).
/// A file with several hard links is counted once, where the walk meets it first.

#ifndef HOUSE_FEATURES_EXPLORER_EXPLORER_HPP
#define HOUSE_FEATURES_EXPLORER_EXPLORER_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "takt/core/status.hpp"

namespace house::explorer {

struct ExplorerFile final {
    std::string name;
    std::uint64_t bytes{0U};  ///< space on disk
};

struct ExplorerNode final {
    std::string name;                       ///< the root: its full path; below it, the folder's name
    std::uint64_t bytes{0U};                ///< space on disk of everything below, the folder's own entries included
    std::uint64_t files{0U};                ///< non-folder entries below, all levels
    std::uint64_t folders{0U};              ///< folders below, all levels
    std::vector<ExplorerNode> children;     ///< the largest child folders, biggest first (ties by name)
    std::vector<ExplorerFile> large_files;  ///< the largest files directly in this folder, biggest first
    /// What was not kept: bytes == own + the children's + large_files' + these.
    std::uint64_t other_folder_count{0U};
    std::uint64_t other_folder_bytes{0U};
    std::uint64_t other_file_count{0U};
    std::uint64_t other_file_bytes{0U};
    std::uint64_t own_bytes{0U};  ///< the folder entry itself (its blocks), counted in bytes
    bool unreadable{false};       ///< could not be listed (no permission): its size is unknown
    bool cut{false};              ///< deeper than the depth limit: not entered
};

enum class ReferenceKind : std::uint8_t {
    kMountPoint,  ///< another file system: not entered, not counted
    kSwapFile,    ///< in use by the kernel as swap: counted, but not something to delete
};

[[nodiscard]] std::string_view reference_kind_name(ReferenceKind kind) noexcept;

struct Reference final {
    std::string path;
    ReferenceKind kind{ReferenceKind::kMountPoint};
    std::uint64_t bytes{0U};  ///< swap files: their space; mount points: 0
};

struct ExploreOptions final {
    std::size_t top_folders{30U};
    std::size_t top_files{30U};
    std::uint32_t max_depth{64U};
    const std::atomic<bool>* cancel{nullptr};
    std::function<void(std::string_view)> on_folder;
    /// The swap files in use (read_swap_files()): shown as reference rows when met.
    std::vector<std::string> swap_files;
};

struct ExploreResult final {
    ExplorerNode root;
    std::vector<Reference> references;
    std::uint64_t errors{0U};  ///< entries or folders that could not be read
    bool cancelled{false};     ///< the totals are then incomplete
};

/// The most folders or files kept per folder.
inline constexpr std::size_t kMaxTop{1000U};

/// Explores the folder @p path (absolute and normalized). Blocks; run it on a worker thread.
/// @return kOk; walk_tree()'s errors (kNotFound for a path that is no folder, kInvalidArgument, kSystemError).
[[nodiscard]] takt::Status explore(std::string_view path, const ExploreOptions& options, ExploreResult& result);

/// @return the swap files of /proc/swaps text @p text (lines whose type is "file"), octal escapes decoded.
[[nodiscard]] std::vector<std::string> parse_swaps(std::string_view text);
/// @return the swap files in use on this machine (empty when /proc/swaps cannot be read).
[[nodiscard]] std::vector<std::string> read_swap_files();

enum class Relation : std::uint8_t {
    kCovers,  ///< the folder is at or below the item's path: cleaning the item removes it (or part of it)
    kInside,  ///< the item's path is inside the folder
};

struct CatalogMatch final {
    std::string item_id;
    std::string item_name;
    Relation relation{Relation::kCovers};
    std::string item_path;  ///< the item's path that matched, expanded for its owner (wildcards kept)
};

/// @return the catalog items that cover @p path or lie inside it, items' paths expanded for their owners in
///         @p users (system items: for the first user, or with no variables when there is none). At most @p limit.
///         Lexical: whether the item's files exist is not looked at (see present()).
[[nodiscard]] std::vector<CatalogMatch> catalog_matches(std::string_view path, const std::vector<core::Item>& items,
                                                        const std::vector<core::TargetUser>& users,
                                                        std::size_t limit = 50U);

/// @return false when @p match's path has no wildcard and does not exist: an item of a program not used here.
[[nodiscard]] bool present(const CatalogMatch& match);

}  // namespace house::explorer

#endif  // HOUSE_FEATURES_EXPLORER_EXPLORER_HPP
