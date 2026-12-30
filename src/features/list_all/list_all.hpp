/// @file list_all.hpp
/// @brief List-all (docs/FEATURES.md, 4): every file and folder under a path with its category and kind, and the
///        totals per category, kind and catalog item. Reads only; nothing here deletes.
///
/// One streaming pass of platform::walk_tree: each entry is classified when it is met and handed to a callback, never
/// kept, so memory stays small however many files there are (the totals are a few tables; only the identities of
/// files with several hard links are remembered, to count them once). Links are not followed and other file systems
/// are not entered (they are listed as folders with a note).
///
/// The kind comes from the extension (case-insensitive) and, for a regular file with no extension (or a number as
/// its last one, as in `python3.8`), from its first bytes: "\x7f""ELF" is a Program, "#!" a Script. The category is
/// the group of the catalog item that covers the entry, the deepest one when several do, or "none" ("not in the
/// catalog"). Items of the `reference` group (which only show a size, such as /home) are left out, or they would
/// cover everything under them.

#ifndef HOUSE_FEATURES_LIST_ALL_LIST_ALL_HPP
#define HOUSE_FEATURES_LIST_ALL_LIST_ALL_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/context.hpp"
#include "core/model/item.hpp"
#include "platform/fs_tree.hpp"
#include "takt/core/status.hpp"

namespace house::list_all {

enum class FileKind : std::uint8_t {
    kFolder,
    kDocument,
    kImage,
    kVideo,
    kAudio,
    kArchive,  ///< archives and package files (.deb, .rpm, .snap, .flatpak)
    kDiskImage,
    kProgram,    ///< executables, libraries and compiled objects (ELF files, .so, .a, .o, .AppImage, .pyc)
    kScript,     ///< a file that starts with "#!" and has no extension
    kCode,       ///< source and configuration by extension (.c, .py, .sh, .json...)
    kLogOrTemp,  ///< logs, temporary and backup files
    kOther,
};

inline constexpr std::size_t kKindCount{12U};

/// @return the kind's key in JSON and tables: "folder", "document", "disk-image", "log-temp"...
[[nodiscard]] std::string_view kind_key(FileKind kind) noexcept;
/// @return the kind's title: "Folder", "Disk image", "Log or temp"...
[[nodiscard]] std::string_view kind_title(FileKind kind) noexcept;

/// @return the kind of the file called @p name by its extension; kOther for an extension that is not known; no value
///         when the name has no extension (or only a number as one), so the first bytes decide: see kind_by_head().
[[nodiscard]] std::optional<FileKind> kind_by_name(std::string_view name) noexcept;

/// @return kProgram for an ELF file, kScript for "#!", kOther for anything else (@p head: the file's first bytes).
[[nodiscard]] FileKind kind_by_head(std::string_view head) noexcept;

/// How much a place holds: counted entries, and bytes of space on disk (counted at files).
struct Tally final {
    std::uint64_t files{0U};  ///< entries that are not folders
    std::uint64_t folders{0U};
    std::uint64_t bytes{0U};
};

/// The cursor of one folder in the catalog's patterns: which patterns can still match below it, and which item covers
/// it. Kept per open folder by the walk, so each entry costs a look at a few patterns, not at the whole catalog.
struct CategoryCursor final {
    std::vector<std::uint32_t> active;  ///< patterns whose first `depth` components match and that are longer
    std::size_t depth{0U};              ///< components consumed
    std::int64_t item{-1};              ///< index of the covering item in the catalog's list; -1 for none
};

/// The catalog's items as patterns to compare an entry with, built once.
class CategoryIndex final {
public:
    /// @p items must outlive the index. Paths are expanded for the items' owners among @p users.
    CategoryIndex(const std::vector<core::Item>& items, const std::vector<core::TargetUser>& users);

    /// @return the cursor of the root of the file system, nothing consumed.
    [[nodiscard]] CategoryCursor start() const;
    /// @return the cursor of the child called @p component of the folder at @p parent.
    [[nodiscard]] CategoryCursor descend(const CategoryCursor& parent, std::string_view component) const;
    /// @return the item covering the child called @p component of the folder at @p parent: the parent's, or a more
    ///         specific one; -1 for none. Cheaper than descend(), for entries that are not folders.
    [[nodiscard]] std::int64_t classify(const CategoryCursor& parent, std::string_view component) const;

    [[nodiscard]] const core::Item* item(std::int64_t index) const noexcept;
    [[nodiscard]] std::size_t item_count() const noexcept {
        return items_->size();
    }

private:
    struct Pattern final {
        std::vector<std::string> components;  ///< up to a `**`, which matches anything below
        std::uint32_t item{0U};
    };

    std::int64_t step(const CategoryCursor& parent, std::string_view component,
                      std::vector<std::uint32_t>* active) const;

    const std::vector<core::Item>* items_;
    std::vector<Pattern> patterns_;
};

/// @return "none" for a null @p item (not in the catalog), else the name of its group.
[[nodiscard]] std::string_view category_key(const core::Item* item) noexcept;

/// One entry as list-all reports it. Valid only during the callback.
struct ListEntry final {
    std::string_view path;
    platform::EntryKind type{platform::EntryKind::kFile};
    FileKind kind{FileKind::kOther};
    std::string_view category;        ///< "none" or a group name
    const core::Item* item{nullptr};  ///< the covering item, if any
    std::uint64_t size{0U};           ///< the size the entry reports (st_size)
    std::uint64_t bytes{0U};          ///< space on disk
    bool counted{true};               ///< false for another hard link of a file already met: not added to the totals
    std::string_view note;            ///< "mount-point" or "too-deep" for a folder not entered, else empty
};

struct ItemTotal final {
    std::string id;
    std::string name;
    core::Group group{core::Group::kSafe};
    Tally tally;
};

struct Totals final {
    Tally all;
    /// By group in kAllGroups order, then "none" last.
    std::array<Tally, core::kAllGroups.size() + 1U> by_category{};
    std::array<Tally, kKindCount> by_kind{};
    std::vector<ItemTotal> by_item;  ///< items that cover something, biggest first (ties by id)
    std::uint64_t errors{0U};        ///< entries or folders that could not be read
    bool cancelled{false};           ///< the totals are then incomplete
};

/// @return the key of by_category[@p index]: a group name, or "none" for the last.
[[nodiscard]] std::string_view category_key_at(std::size_t index) noexcept;

struct ListOptions final {
    std::uint32_t max_depth{64U};
    const std::atomic<bool>* cancel{nullptr};
    /// Called for each entry as it is met, on the walking thread. Empty: only the totals are made.
    std::function<void(const ListEntry&)> on_entry;
    /// Called with each folder's path as the walk enters it (for a progress line). The caller throttles.
    std::function<void(std::string_view)> on_folder;
};

/// Lists @p path (absolute and normalized). Blocks; run it on a worker thread.
/// @return kOk; walk_tree()'s errors (kNotFound for a path that is no folder, kInvalidArgument, kSystemError).
[[nodiscard]] takt::Status list_all(std::string_view path, const CategoryIndex& index, const ListOptions& options,
                                    Totals& totals);

}  // namespace house::list_all

#endif  // HOUSE_FEATURES_LIST_ALL_LIST_ALL_HPP
