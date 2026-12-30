#include "features/explorer/explorer_format.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <utility>

#include "core/format.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"
#include "platform/paths.hpp"
#include "takt/json/json_writer.hpp"

namespace house::explorer {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] ExplorerRow folder_row(const ExplorerNode& node, const std::size_t depth, std::string path) {
    ExplorerRow row{};
    row.kind = RowKind::kFolder;
    row.depth = depth;
    row.name = node.name;
    row.path = std::move(path);
    row.bytes = node.bytes;
    row.files = node.files;
    row.folders = node.folders;
    row.unreadable = node.unreadable;
    row.cut = node.cut;
    row.node = &node;
    return row;
}

/// "1 file" or "3 files": @p one and @p many are the two patterns, each with {0} for the number.
[[nodiscard]] std::string plural(const std::uint64_t count, const std::string_view one, const std::string_view many) {
    return fill((count == 1U) ? one : many, {std::to_string(count)});
}

/// A row still to be emitted, with what is needed to expand it.
struct Pending final {
    ExplorerRow row;
};

[[nodiscard]] std::string share_of(const std::uint64_t bytes, const std::uint64_t total) {
    std::array<char, 16U> buffer{};
    const double share{(total > 0U) ? ((100.0 * static_cast<double>(bytes)) / static_cast<double>(total)) : 0.0};
    const int written{std::snprintf(buffer.data(), buffer.size(), "%5.1f%%", share)};
    return (written > 0) ? std::string{buffer.data()} : std::string{};
}

[[nodiscard]] const char* row_kind_name(const RowKind kind) noexcept {
    const char* name{"other"};
    if (kind == RowKind::kFolder) {
        name = "folder";
    } else if (kind == RowKind::kFile) {
        name = "file";
    } else {
        // kOther
    }
    return name;
}

}  // namespace

std::vector<ExplorerEntry> entries_of_node(const ExplorerNode& node) {
    std::vector<ExplorerEntry> entries{};
    entries.reserve(node.children.size() + node.large_files.size());
    for (const ExplorerNode& child : node.children) {
        entries.push_back(ExplorerEntry{&child, nullptr, child.bytes, &child.name});
    }
    for (const ExplorerFile& file : node.large_files) {
        entries.push_back(ExplorerEntry{nullptr, &file, file.bytes, &file.name});
    }
    std::stable_sort(entries.begin(), entries.end(), [](const ExplorerEntry& left, const ExplorerEntry& right) {
        return (left.bytes != right.bytes) ? (left.bytes > right.bytes) : (*left.name < *right.name);
    });
    return entries;
}

bool other_entries_row(const ExplorerNode& node, const std::vector<ExplorerEntry>& entries, const std::size_t shown,
                       const std::size_t depth, const std::string& path, ExplorerRow& row) {
    std::uint64_t folders{node.other_folder_count};
    std::uint64_t files{node.other_file_count};
    std::uint64_t bytes{node.other_folder_bytes + node.other_file_bytes};
    for (std::size_t index{shown}; index < entries.size(); ++index) {
        bytes += entries[index].bytes;
        if (entries[index].folder != nullptr) {
            ++folders;
        } else {
            ++files;
        }
    }
    if ((folders == 0U) && (files == 0U)) {
        return false;
    }
    row = ExplorerRow{};
    row.kind = RowKind::kOther;
    row.depth = depth;
    row.path = path;
    row.bytes = bytes;
    row.folders = folders;
    row.other_files = files;
    std::string text{"("};
    if (folders > 0U) {
        text += plural(folders, tr("{0} other folder"), tr("{0} other folders"));
    }
    if (files > 0U) {
        text += ((folders > 0U) ? ", " : "") + plural(files, tr("{0} other file"), tr("{0} other files"));
    }
    row.name = text + ")";
    return true;
}

std::vector<ExplorerRow> flatten(const ExploreResult& result, const std::size_t depth, const std::size_t top) {
    std::vector<ExplorerRow> rows{};
    std::vector<Pending> stack{};
    stack.push_back(Pending{folder_row(result.root, 0U, result.root.name)});
    const std::size_t limit{std::max(top, std::size_t{1U})};
    // Each pass emits one row and pushes at most limit + 1 rows of its folder; every node is pushed once, and the
    // tree is finite, so the loop ends.
    while (!stack.empty()) {
        ExplorerRow row{std::move(stack.back().row)};
        stack.pop_back();
        const ExplorerNode* const node{row.node};
        const std::size_t level{row.depth};
        const std::string path{row.path};
        rows.push_back(std::move(row));
        if ((node == nullptr) || (level >= depth) || node->cut || node->unreadable) {
            continue;
        }
        const std::vector<ExplorerEntry> entries{entries_of_node(*node)};
        const std::size_t shown{std::min(entries.size(), limit)};
        std::vector<ExplorerRow> children{};
        for (std::size_t index{0U}; index < shown; ++index) {
            const ExplorerEntry& entry{entries[index]};
            if (entry.folder != nullptr) {
                children.push_back(
                    folder_row(*entry.folder, level + 1U, platform::join_path(path, entry.folder->name)));
            } else {
                ExplorerRow file{};
                file.kind = RowKind::kFile;
                file.depth = level + 1U;
                file.name = entry.file->name;
                file.path = platform::join_path(path, entry.file->name);
                file.bytes = entry.file->bytes;
                children.push_back(std::move(file));
            }
        }
        ExplorerRow other{};
        if (other_entries_row(*node, entries, shown, level + 1U, path, other)) {
            children.push_back(std::move(other));
        }
        // Pushed in reverse, so the biggest comes out first.
        for (auto it{children.rbegin()}; it != children.rend(); ++it) {
            stack.push_back(Pending{std::move(*it)});
        }
    }
    return rows;
}

std::string render_text(const ExploreResult& result, const std::vector<ExplorerRow>& rows) {
    std::string text{};
    const std::uint64_t total{result.root.bytes};
    for (const ExplorerRow& row : rows) {
        std::string size{core::format_bytes(row.bytes)};
        if (size.size() < 10U) {
            size.insert(0U, 10U - size.size(), ' ');
        }
        text += size + "  " + share_of(row.bytes, total) + "  " + std::string(row.depth * 2U, ' ') + row.name;
        if ((row.kind == RowKind::kFolder) && (row.depth > 0U)) {
            text += "/";
        }
        if (row.unreadable) {
            text += tr("  (cannot be read)");
        } else if (row.cut) {
            text += tr("  (too deep, not entered)");
        } else {
            // nothing more to say
        }
        text += "\n";
    }
    text += "\n" +
            fill(tr("{0} in {1} and {2}."),
                 {core::format_bytes(total), plural(result.root.files, tr("{0} file"), tr("{0} files")),
                  plural(result.root.folders, tr("{0} folder"), tr("{0} folders"))}) +
            "\n";
    for (const Reference& reference : result.references) {
        if (reference.kind == ReferenceKind::kMountPoint) {
            text += fill(tr("Not counted: {0} (another file system is mounted there)"), {reference.path}) + "\n";
        } else {
            text += fill(tr("Swap file: {0} ({1}, in use by the system: turn it off before removing it)"),
                         {reference.path, core::format_bytes(reference.bytes)}) +
                    "\n";
        }
    }
    if (result.errors > 0U) {
        text += fill(tr("{0} could not be read: the sizes are at least these."),
                     {plural(result.errors, tr("{0} entry"), tr("{0} entries"))}) +
                "\n";
    }
    if (result.cancelled) {
        text += std::string{tr("Cancelled: the sizes are incomplete.")} + "\n";
    }
    return text;
}

std::string render_json(const ExploreResult& result, const std::vector<ExplorerRow>& rows) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("path");
        writer.string(result.root.name);
        writer.key("bytes");
        writer.unsigned_number(result.root.bytes);
        writer.key("files");
        writer.unsigned_number(result.root.files);
        writer.key("folders");
        writer.unsigned_number(result.root.folders);
        writer.key("errors");
        writer.unsigned_number(result.errors);
        writer.key("cancelled");
        writer.boolean(result.cancelled);
        writer.key("rows");
        writer.begin_array();
        for (const ExplorerRow& row : rows) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("kind");
            writer.string(row_kind_name(row.kind));
            writer.key("depth");
            writer.unsigned_number(row.depth);
            writer.key("path");
            writer.string(row.path);
            writer.key("name");
            writer.string(row.name);
            writer.key("bytes");
            writer.unsigned_number(row.bytes);
            if (row.kind == RowKind::kFolder) {
                writer.key("files");
                writer.unsigned_number(row.files);
                writer.key("folders");
                writer.unsigned_number(row.folders);
                writer.key("unreadable");
                writer.boolean(row.unreadable);
                writer.key("cut");
                writer.boolean(row.cut);
            } else if (row.kind == RowKind::kOther) {
                writer.key("folders");
                writer.unsigned_number(row.folders);
                writer.key("files");
                writer.unsigned_number(row.other_files);
            } else {
                // a file: its size says it all
            }
            writer.end_object();
        }
        writer.end_array();
        writer.key("references");
        writer.begin_array();
        for (const Reference& reference : result.references) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("path");
            writer.string(reference.path);
            writer.key("kind");
            writer.string(reference_kind_name(reference.kind));
            writer.key("bytes");
            writer.unsigned_number(reference.bytes);
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    });
}

}  // namespace house::explorer
