#include "features/finder/finder_format.hpp"

#include "core/clock.hpp"
#include "core/format.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"

namespace house::finder {

using core::fill;
using core::tr;

namespace {

[[nodiscard]] std::string mib_text(const std::uint64_t bytes) {
    return std::to_string(bytes / kMiB);
}

/// One line of a list: size, day, path, and a note for a file with other hard links (deleting it frees nothing).
[[nodiscard]] std::string file_line(const FoundFile& file) {
    std::string line{
        fill(tr("{0}  {1}  {2}"), {core::format_bytes(file.identity.size), day_of(file.mtime), file.path})};
    if (file.links > 1U) {
        line += "  ";
        line += tr("(has other hard links: deleting it alone frees nothing)");
    }
    return line;
}

void add_more(std::string& text, const std::uint64_t total, const std::size_t shown) {
    if (total > shown) {
        text += "  " + fill(tr("... and {0} more (--top=N shows more)"), {std::to_string(total - shown)}) + "\n";
    }
}

void add_list(std::string& text, const std::string& heading, const std::vector<FoundFile>& files,
              const std::uint64_t total) {
    text += "\n" + heading + "\n";
    for (const FoundFile& file : files) {
        text += "  " + file_line(file) + "\n";
    }
    if (files.empty()) {
        text += "  " + std::string{tr("None.")} + "\n";
    }
    add_more(text, total, files.size());
}

void add_duplicates(std::string& text, const FindResult& result, const FindOptions& options) {
    text += "\n" +
            fill(tr("Duplicate files (the same contents, {0} MiB or more), most space first:"),
                 {mib_text(options.min_bytes)}) +
            "\n";
    for (const DuplicateSet& set : result.duplicates) {
        const FoundFile& keep{set.copies.front()};
        text += "  " +
                fill(tr("{0} copies of {1} each; removing the others would free {2}. Keep (oldest): {3}"),
                     {std::to_string(set.copies.size()), core::format_bytes(keep.identity.size),
                      core::format_bytes(set.reclaimable), keep.path}) +
                "\n";
        for (std::size_t index{1U}; index < set.copies.size(); ++index) {
            text += "    " + file_line(set.copies[index]) + "\n";
        }
    }
    if (result.duplicates.empty()) {
        text += "  " + std::string{tr("None.")} + "\n";
    }
    add_more(text, result.duplicate_total, result.duplicates.size());
    if (result.reclaimable > 0U) {
        text += fill(tr("Removing every extra copy would free {0}."), {core::format_bytes(result.reclaimable)}) + "\n";
    }
}

void add_closing(std::string& text, const FindResult& result, const FindOptions& options) {
    text += "\n";
    if (result.cancelled) {
        text += std::string{tr("Stopped before the end: the lists cover what was searched until then.")} + "\n";
    }
    if (result.errors > 0U) {
        text += fill(tr("{0} files or folders could not be read."), {std::to_string(result.errors)}) + "\n";
    }
    if (result.skipped > 0U) {
        text += fill(tr("{0} files were not compared: too many files of one size look alike."),
                     {std::to_string(result.skipped)}) +
                "\n";
    }
    text += options.hidden ? tr("Nothing was changed. Other file systems and links were not searched.")
                           : tr("Nothing was changed. Hidden files and folders, other file systems and links were not "
                                "searched (--hidden searches hidden ones).");
}

void write_file(takt::JsonWriter& writer, const FoundFile& file) {
    writer.begin_object(takt::JsonLayout::kInline);
    writer.key("path");
    writer.string(file.path);
    writer.key("size");
    writer.unsigned_number(file.identity.size);
    writer.key("bytes");
    writer.unsigned_number(file.bytes);
    writer.key("mtime");
    writer.signed_number(file.mtime);
    writer.key("links");
    writer.unsigned_number(file.links);
    writer.end_object();
}

void write_files(takt::JsonWriter& writer, const std::vector<FoundFile>& files) {
    writer.begin_array();
    for (const FoundFile& file : files) {
        write_file(writer, file);
    }
    writer.end_array();
}

void write_strings(takt::JsonWriter& writer, const std::vector<std::string>& values) {
    writer.begin_array(takt::JsonLayout::kInline);
    for (const std::string& value : values) {
        writer.string(value);
    }
    writer.end_array();
}

}  // namespace

std::string day_of(const std::int64_t mtime) {
    const std::string stamp{core::format_utc(mtime)};
    return (stamp.size() >= 10U) ? stamp.substr(0U, 10U) : std::string{"?"};
}

std::string render_text(const FindResult& result, const FindOptions& options) {
    std::string text{};
    for (const std::string& folder : result.missing) {
        text += fill(tr("Not a folder, not searched: {0}"), {folder}) + "\n";
    }
    if (result.folders.empty()) {
        text += tr("No folder was searched.");
        return text;
    }
    text += fill(tr("Searched {0} files ({1}) in: {2}"),
                 {std::to_string(result.files), core::format_bytes(result.bytes), result.folders.front()});
    for (std::size_t index{1U}; index < result.folders.size(); ++index) {
        text += ", " + result.folders[index];
    }
    text += "\n";
    if (options.large) {
        add_list(text, fill(tr("Large files ({0} MiB or more), biggest first:"), {mib_text(options.large_bytes)}),
                 result.large, result.large_total);
    }
    if (options.old) {
        add_list(text,
                 fill(tr("Old files (not changed for {0} days, {1} MiB or more), biggest first:"),
                      {std::to_string(options.old_days), mib_text(options.min_bytes)}),
                 result.old, result.old_total);
    }
    if (options.duplicates) {
        add_duplicates(text, result, options);
    }
    add_closing(text, result, options);
    return text;
}

std::string render_json(const FindResult& result, const FindOptions& options) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("folders");
        write_strings(writer, result.folders);
        writer.key("missing");
        write_strings(writer, result.missing);
        writer.key("files");
        writer.unsigned_number(result.files);
        writer.key("bytes");
        writer.unsigned_number(result.bytes);
        writer.key("limits");
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("large_bytes");
        writer.unsigned_number(options.large_bytes);
        writer.key("old_days");
        writer.unsigned_number(options.old_days);
        writer.key("min_bytes");
        writer.unsigned_number(options.min_bytes);
        writer.key("top");
        writer.unsigned_number(options.top);
        writer.end_object();
        writer.key("large");
        write_files(writer, result.large);
        writer.key("large_total");
        writer.unsigned_number(result.large_total);
        writer.key("old");
        write_files(writer, result.old);
        writer.key("old_total");
        writer.unsigned_number(result.old_total);
        writer.key("duplicates");
        writer.begin_array();
        for (const DuplicateSet& set : result.duplicates) {
            writer.begin_object();
            writer.key("reclaimable");
            writer.unsigned_number(set.reclaimable);
            writer.key("keep");
            write_file(writer, set.copies.front());
            writer.key("others");
            writer.begin_array();
            for (std::size_t index{1U}; index < set.copies.size(); ++index) {
                write_file(writer, set.copies[index]);
            }
            writer.end_array();
            writer.end_object();
        }
        writer.end_array();
        writer.key("duplicate_total");
        writer.unsigned_number(result.duplicate_total);
        writer.key("reclaimable");
        writer.unsigned_number(result.reclaimable);
        writer.key("errors");
        writer.unsigned_number(result.errors);
        writer.key("skipped");
        writer.unsigned_number(result.skipped);
        writer.key("cancelled");
        writer.boolean(result.cancelled);
        writer.end_object();
    });
}

}  // namespace house::finder
