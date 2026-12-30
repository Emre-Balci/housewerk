#include "features/list_all/list_all_format.hpp"

#include <algorithm>

#include "core/format.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"
#include "takt/json/json_writer.hpp"

namespace house::list_all {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] std::string_view entry_type_name(const platform::EntryKind type) noexcept {
    std::string_view name{"other"};
    switch (type) {
        case platform::EntryKind::kFolder:
            name = "folder";
            break;
        case platform::EntryKind::kFile:
            name = "file";
            break;
        case platform::EntryKind::kLink:
            name = "link";
            break;
        case platform::EntryKind::kOther:
            break;
    }
    return name;
}

constexpr std::size_t kNameWidth{40U};

[[nodiscard]] std::string pad_right(const std::string_view text, const std::size_t width) {
    std::string out{text};
    if (out.size() < width) {
        out.append(width - out.size(), ' ');
    }
    return out;
}

[[nodiscard]] std::string pad_left(const std::string_view text, const std::size_t width) {
    std::string out{};
    if (text.size() < width) {
        out.assign(width - text.size(), ' ');
    }
    out += text;
    return out;
}

/// The line of a table: a name, then files, folders and the space on disk.
[[nodiscard]] std::string table_row(const std::string_view name, const std::size_t name_width, const Tally& tally) {
    return "  " + pad_right(name, name_width) + pad_left(std::to_string(tally.files), 12U) +
           pad_left(std::to_string(tally.folders), 10U) + pad_left(core::format_bytes(tally.bytes), 12U) + "\n";
}

[[nodiscard]] std::string table_head(const std::string_view title, const std::size_t name_width) {
    return "\n" + pad_right(title, name_width + 2U) + pad_left(tr("files"), 12U) + pad_left(tr("folders"), 10U) +
           pad_left(tr("size"), 12U) + "\n";
}

void write_tally(takt::JsonWriter& writer, const Tally& tally) {
    writer.key("files");
    writer.unsigned_number(tally.files);
    writer.key("folders");
    writer.unsigned_number(tally.folders);
    writer.key("bytes");
    writer.unsigned_number(tally.bytes);
}

}  // namespace

std::string render_entry_text(const ListEntry& entry) {
    std::string line{pad_right(entry.category, 10U) + " " + pad_right(kind_key(entry.kind), 10U) + " " +
                     pad_left(core::format_bytes(entry.bytes), 10U) + "  " + std::string{entry.path}};
    if (entry.type == platform::EntryKind::kFolder) {
        line += '/';
    }
    if (!entry.note.empty()) {
        line += (entry.note == "mount-point") ? tr("  (another file system, not entered)")
                                              : tr("  (too deep, not entered)");
    }
    return line;
}

std::string render_entry_json(const ListEntry& entry) {
    return core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("type");
        writer.string("entry");
        writer.key("path");
        writer.string(entry.path);
        writer.key("entry");
        writer.string(entry_type_name(entry.type));
        writer.key("kind");
        writer.string(kind_key(entry.kind));
        writer.key("category");
        writer.string(entry.category);
        if (entry.item != nullptr) {
            writer.key("item");
            writer.string(entry.item->id);
        }
        writer.key("size");
        writer.unsigned_number(entry.size);
        writer.key("bytes");
        writer.unsigned_number(entry.bytes);
        writer.key("counted");
        writer.boolean(entry.counted);
        if (!entry.note.empty()) {
            writer.key("note");
            writer.string(entry.note);
        }
        writer.end_object();
    });
}

std::string render_totals_text(const std::string_view path, const Totals& totals) {
    std::string text{"\n" +
                     fill(tr("Totals for {0}: {1} files, {2} folders, {3} on disk (hard links counted once)"),
                          {path, std::to_string(totals.all.files), std::to_string(totals.all.folders),
                           core::format_bytes(totals.all.bytes)}) +
                     "\n"};
    if (totals.errors > 0U) {
        text += fill(tr("{0} entries or folders could not be read."), {std::to_string(totals.errors)}) + "\n";
    }
    if (totals.cancelled) {
        text += std::string{tr("Stopped before the end: the totals are incomplete.")} + "\n";
    }
    text += table_head(tr("By category"), kNameWidth);
    for (std::size_t index{0U}; index < totals.by_category.size(); ++index) {
        const Tally& tally{totals.by_category[index]};
        if ((tally.files > 0U) || (tally.folders > 0U)) {
            text += table_row(
                (index + 1U == totals.by_category.size()) ? tr("none (not in the catalog)") : category_key_at(index),
                kNameWidth, tally);
        }
    }
    text += table_head(tr("By kind"), kNameWidth);
    for (std::size_t index{0U}; index < totals.by_kind.size(); ++index) {
        const Tally& tally{totals.by_kind[index]};
        if ((tally.files > 0U) || (tally.folders > 0U)) {
            text += table_row(kind_title(static_cast<FileKind>(index)), kNameWidth, tally);
        }
    }
    if (!totals.by_item.empty()) {
        text += table_head(tr("By catalog item"), kNameWidth);
        const std::size_t shown{std::min(totals.by_item.size(), kTextItems)};
        for (std::size_t index{0U}; index < shown; ++index) {
            const ItemTotal& item{totals.by_item[index]};
            text += table_row(item.id.size() >= kNameWidth ? item.id.substr(0U, kNameWidth - 1U) : item.id, kNameWidth,
                              item.tally);
        }
        if (shown < totals.by_item.size()) {
            text += fill(tr("  ... and {0} more items (--json lists all)"),
                         {std::to_string(totals.by_item.size() - shown)}) +
                    "\n";
        }
    }
    return text;
}

std::string render_totals_json(const std::string_view path, const Totals& totals) {
    return core::write_json(0U, [&](takt::JsonWriter& writer) {
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("type");
        writer.string("totals");
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("path");
        writer.string(path);
        write_tally(writer, totals.all);
        writer.key("errors");
        writer.unsigned_number(totals.errors);
        writer.key("cancelled");
        writer.boolean(totals.cancelled);
        writer.key("by_category");
        writer.begin_array(takt::JsonLayout::kInline);
        for (std::size_t index{0U}; index < totals.by_category.size(); ++index) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("category");
            writer.string(category_key_at(index));
            write_tally(writer, totals.by_category[index]);
            writer.end_object();
        }
        writer.end_array();
        writer.key("by_kind");
        writer.begin_array(takt::JsonLayout::kInline);
        for (std::size_t index{0U}; index < totals.by_kind.size(); ++index) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("kind");
            writer.string(kind_key(static_cast<FileKind>(index)));
            write_tally(writer, totals.by_kind[index]);
            writer.end_object();
        }
        writer.end_array();
        writer.key("by_item");
        writer.begin_array(takt::JsonLayout::kInline);
        for (const ItemTotal& item : totals.by_item) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("item");
            writer.string(item.id);
            writer.key("name");
            writer.string(item.name);
            writer.key("category");
            writer.string(core::group_name(item.group));
            write_tally(writer, item.tally);
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    });
}

}  // namespace house::list_all
