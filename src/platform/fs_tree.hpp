/// @file fs_tree.hpp
/// @brief Walking a file tree for a visitor that keeps its own picture of it (the space explorer, list-all). Reads
///        only.
///
/// The same rules as the measuring walk (fs_walk.hpp): every folder is opened with O_NOFOLLOW | O_DIRECTORY and read
/// through its descriptor, entries are examined with fstatat(AT_SYMLINK_NOFOLLOW), a symbolic link is reported as
/// itself and never followed, a folder on another file system is reported and not entered, depth and open
/// descriptors are bounded (one per level), and the walk is iterative. Uses only system calls of Linux 3.10.

#ifndef HOUSE_PLATFORM_FS_TREE_HPP
#define HOUSE_PLATFORM_FS_TREE_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>

#include "takt/core/status.hpp"

static_assert(std::atomic<bool>::is_always_lock_free);

namespace house::platform {

enum class EntryKind : std::uint8_t { kFolder, kFile, kLink, kOther };

/// One entry as the walk met it. Valid only during the visitor call.
struct TreeEntry final {
    std::string_view name;  ///< its name in its folder; for the root, the root's path
    EntryKind kind{EntryKind::kFile};
    std::uint64_t bytes{0U};  ///< space on disk (st_blocks * 512)
    std::uint64_t size{0U};   ///< the size it reports (st_size)
    std::uint64_t device{0U};
    std::uint64_t inode{0U};
    std::uint64_t links{1U};
    std::int64_t mtime{0};
    std::uint32_t mode{0U};  ///< st_mode
};

/// Why a folder was reported without being entered.
enum class NotEntered : std::uint8_t {
    kMountPoint,  ///< another file system is mounted there
    kTooDeep,     ///< deeper than TreeWalkOptions::max_depth
};

class TreeVisitor {
public:
    TreeVisitor() noexcept = default;
    TreeVisitor(const TreeVisitor&) = delete;
    TreeVisitor& operator=(const TreeVisitor&) = delete;
    TreeVisitor(TreeVisitor&&) = delete;
    TreeVisitor& operator=(TreeVisitor&&) = delete;
    virtual ~TreeVisitor() = default;

    /// A folder is entered (the root first, at depth 0); its entries follow, then leave_folder().
    virtual void enter_folder(const TreeEntry& folder, std::size_t depth) = 0;
    /// The folder entered last is done. @p readable is false when it could not be listed (no permission).
    virtual void leave_folder(bool readable) = 0;
    /// An entry of the folder entered last that is not a folder to enter: a file, a link, a socket...
    virtual void file(const TreeEntry& entry) = 0;
    /// A folder of the folder entered last that is not entered, and why.
    virtual void not_entered(const TreeEntry& folder, NotEntered reason) = 0;
};

struct TreeWalkOptions final {
    /// Folders below the root that may be entered.
    std::uint32_t max_depth{64U};
    /// When it turns true, the walk stops before the next entry (every entered folder is still left).
    const std::atomic<bool>* cancel{nullptr};
    /// Called with each folder's path as the walk enters it, on the walking thread. The caller throttles.
    std::function<void(std::string_view)> on_folder;
};

struct TreeWalkStats final {
    std::uint64_t errors{0U};  ///< entries or folders that could not be read
    int first_error{0};
    bool cancelled{false};
};

/// Walks the folder @p path (absolute and normalized) for @p visitor.
/// @return kOk (problems inside the tree are counted in @p stats); kNotFound when @p path does not exist or is not
///         a folder (a link to one is not followed); kInvalidArgument when it is not an absolute normalized path;
///         kSystemError when the root cannot be opened; kInterrupted when cancelled before it began.
[[nodiscard]] takt::Status walk_tree(std::string_view path, const TreeWalkOptions& options, TreeVisitor& visitor,
                                     TreeWalkStats& stats);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_FS_TREE_HPP
