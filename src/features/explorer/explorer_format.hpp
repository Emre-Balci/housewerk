/// @file explorer_format.hpp
/// @brief The explorer's result as rows, as text for the terminal and as JSON: what `housewerk explore` prints and the
///        panel lists. No front-end code.

#ifndef HOUSE_FEATURES_EXPLORER_EXPLORER_FORMAT_HPP
#define HOUSE_FEATURES_EXPLORER_EXPLORER_FORMAT_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "features/explorer/explorer.hpp"

namespace house::explorer {

enum class RowKind : std::uint8_t {
    kFolder,
    kFile,
    kOther,  ///< what a folder holds beyond the rows shown: "12 other folders, 3,400 other files"
};

struct ExplorerRow final {
    RowKind kind{RowKind::kFolder};
    std::size_t depth{0U};  ///< 0 for the root
    std::string name;       ///< the root: its path; others: the name in their folder; kOther: a description
    std::string path;       ///< full path (kOther: its folder's)
    std::uint64_t bytes{0U};
    std::uint64_t files{0U};        ///< folders: files below
    std::uint64_t folders{0U};      ///< folders: folders below; kOther: the folders it stands for
    std::uint64_t other_files{0U};  ///< kOther: the files it stands for
    bool unreadable{false};
    bool cut{false};
    const ExplorerNode* node{nullptr};  ///< folders: the node, while the result lives
};

/// One entry of a folder, a child folder or a large file (exactly one of the pointers is set), for ordering them
/// together. The pointers point into the node.
struct ExplorerEntry final {
    const ExplorerNode* folder{nullptr};
    const ExplorerFile* file{nullptr};
    std::uint64_t bytes{0U};
    const std::string* name{nullptr};
};

/// @return the kept child folders and large files of @p node together, biggest first (ties by name).
[[nodiscard]] std::vector<ExplorerEntry> entries_of_node(const ExplorerNode& node);

/// The "other" row of @p node at @p depth in the folder whose full path is @p path: what the folder holds beyond the
/// first @p shown of @p entries (entries_of_node(node)) plus what was not kept.
/// @return false (and @p row untouched) when there is nothing more.
[[nodiscard]] bool other_entries_row(const ExplorerNode& node, const std::vector<ExplorerEntry>& entries,
                                     std::size_t shown, std::size_t depth, const std::string& path, ExplorerRow& row);

/// @return the tree as rows in display order (each folder followed by its biggest entries, folders and files
///         together, biggest first), down to @p depth levels below the root, at most @p top entries per folder
///         plus one kOther row for the rest.
[[nodiscard]] std::vector<ExplorerRow> flatten(const ExploreResult& result, std::size_t depth, std::size_t top);

/// @return the rows as text: size, share of the root, then the name indented by depth (folders end in '/'); then
///         the reference rows and the errors.
[[nodiscard]] std::string render_text(const ExploreResult& result, const std::vector<ExplorerRow>& rows);

/// @return `{"schema":1,"path","bytes","files","folders","errors","cancelled","rows":[...],"references":[...]}`.
[[nodiscard]] std::string render_json(const ExploreResult& result, const std::vector<ExplorerRow>& rows);

}  // namespace house::explorer

#endif  // HOUSE_FEATURES_EXPLORER_EXPLORER_FORMAT_HPP
