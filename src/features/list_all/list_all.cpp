#include "features/list_all/list_all.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

#include "core/guards/path_match.hpp"
#include "core/model/item_paths.hpp"
#include "core/text.hpp"
#include "platform/fs_head.hpp"
#include "platform/paths.hpp"

namespace house::list_all {

using core::tr;

namespace {

/// The extensions of each kind, lower case, each between semicolons. Each extension is in one list; where a real one
/// belongs to two kinds the earlier kind wins (".ts" is TypeScript and an MPEG transport stream: video).
struct KindExtensions final {
    FileKind kind;
    std::string_view extensions;
};

constexpr std::array<KindExtensions, 9U> kKindExtensions{{
    {FileKind::kDocument,
     ";pdf;doc;docx;docm;dot;dotx;xls;xlsx;xlsm;xlsb;ppt;pptx;pptm;odt;ods;odp;odg;rtf;txt;md;rst;csv;tsv;epub;mobi;"
     "azw3;djvu;tex;pages;numbers;key;xps;oxps;"},
    {FileKind::kImage,
     ";jpg;jpeg;jfif;png;gif;bmp;tif;tiff;webp;heic;heif;avif;ico;icns;svg;psd;xcf;raw;cr2;cr3;nef;arw;dng;orf;rw2;raf;"
     "eps;ai;xpm;"},
    {FileKind::kVideo, ";mp4;m4v;mkv;avi;mov;wmv;webm;mpg;mpeg;m2ts;mts;ts;flv;3gp;vob;ogv;"},
    {FileKind::kAudio, ";mp3;wav;flac;aac;ogg;oga;opus;m4a;wma;aiff;aif;mid;midi;alac;ape;"},
    {FileKind::kArchive,
     ";zip;7z;rar;tar;gz;tgz;bz2;tbz2;xz;txz;zst;lz;lzma;lz4;z;cab;arj;jar;war;ear;whl;apk;crx;cpio;deb;rpm;snap;"
     "flatpak;"},
    {FileKind::kDiskImage, ";iso;img;vhd;vhdx;vmdk;vdi;qcow;qcow2;wim;dmg;squashfs;sqsh;"},
    {FileKind::kProgram, ";so;a;o;ko;elf;appimage;pyc;pyo;class;exe;dll;node;pyd;"},
    {FileKind::kCode,
     ";c;cc;cpp;cxx;h;hh;hpp;hxx;inl;java;kt;kts;scala;go;rs;py;pyi;rb;php;pl;pm;lua;swift;m;mm;js;mjs;cjs;tsx;jsx;vue;"
     "svelte;html;htm;css;scss;less;sql;sh;bash;zsh;fish;json;xml;yaml;yml;toml;ini;cfg;conf;cmake;mk;gradle;dart;r;jl;"
     "ipynb;patch;diff;service;timer;desktop;"},
    {FileKind::kLogOrTemp,
     ";log;tmp;temp;bak;old;cache;part;partial;crdownload;download;trace;swp;swo;dmp;core;orig;rej;journal;dpkg-old;"
     "dpkg-new;dpkg-dist;dpkg-bak;rpmsave;rpmnew;rpmorig;pacnew;pacsave;"},
}};

constexpr std::size_t kMaxExtension{16U};
constexpr std::size_t kMaxVersionParts{8U};

[[nodiscard]] bool all_digits(const std::string_view text) noexcept {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](const char c) noexcept { return (c >= '0') && (c <= '9'); });
}

/// @return true when @p name ends in a dot and at least one character, with a name before the dot.
[[nodiscard]] bool has_extension(const std::string_view name) noexcept {
    const std::size_t dot{name.rfind('.')};
    return (dot != std::string_view::npos) && (dot > 0U) && ((dot + 1U) < name.size());
}

[[nodiscard]] FileKind kind_of_extension(const std::string_view extension) noexcept {
    if (extension.size() > kMaxExtension) {
        return FileKind::kOther;
    }
    std::array<char, kMaxExtension + 2U> key{};
    std::size_t length{0U};
    key[length++] = ';';
    for (const char c : extension) {
        key[length++] = ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
    }
    key[length++] = ';';
    const std::string_view wanted{key.data(), length};
    FileKind kind{FileKind::kOther};
    for (const KindExtensions& entry : kKindExtensions) {
        if (entry.extensions.find(wanted) != std::string_view::npos) {
            kind = entry.kind;
            break;
        }
    }
    return kind;
}

[[nodiscard]] std::size_t group_index(const core::Group group) noexcept {
    std::size_t index{0U};
    for (std::size_t position{0U}; position < core::kAllGroups.size(); ++position) {
        if (core::kAllGroups[position] == group) {
            index = position;
        }
    }
    return index;
}

/// Classifies and counts the entries the walk reports; one frame per open folder.
class ListVisitor final : public platform::TreeVisitor {
public:
    ListVisitor(const CategoryIndex& index, const ListOptions& options, Totals& totals)
        : index_{&index}, options_{&options}, totals_{&totals}, item_tallies_(index.item_count()) {}

    void enter_folder(const platform::TreeEntry& folder, const std::size_t depth) override {
        static_cast<void>(depth);
        Frame frame{};
        if (frames_.empty()) {
            frame.path = std::string{folder.name};
            frame.cursor = index_->start();
            for (const std::string_view component : core::guards_detail::split_components(frame.path)) {
                frame.cursor = index_->descend(frame.cursor, component);
            }
        } else {
            frame.path = platform::join_path(frames_.back().path, folder.name);
            frame.cursor = index_->descend(frames_.back().cursor, folder.name);
        }
        frames_.push_back(std::move(frame));
        report(folder, frames_.back().path, FileKind::kFolder, frames_.back().cursor.item, true, std::string_view{});
    }

    void leave_folder(const bool readable) override {
        static_cast<void>(readable);
        frames_.pop_back();
    }

    void file(const platform::TreeEntry& entry) override {
        const Frame& frame{frames_.back()};
        const std::string path{platform::join_path(frame.path, entry.name)};
        bool counted{true};
        FileKind kind{FileKind::kOther};
        if (entry.kind == platform::EntryKind::kFile) {
            counted = !((entry.links > 1U) && !linked_.insert(std::make_pair(entry.device, entry.inode)).second);
            kind = kind_of_file(entry, path);
        }
        report(entry, path, kind, index_->classify(frame.cursor, entry.name), counted, std::string_view{});
    }

    void not_entered(const platform::TreeEntry& folder, const platform::NotEntered reason) override {
        const Frame& frame{frames_.back()};
        report(folder, platform::join_path(frame.path, folder.name), FileKind::kFolder,
               index_->classify(frame.cursor, folder.name), true,
               (reason == platform::NotEntered::kMountPoint) ? std::string_view{"mount-point"}
                                                             : std::string_view{"too-deep"});
    }

    /// Moves the per-item tallies into @p totals.
    void finish() {
        for (std::size_t position{0U}; position < item_tallies_.size(); ++position) {
            const Tally& tally{item_tallies_[position]};
            const core::Item* const item{index_->item(static_cast<std::int64_t>(position))};
            if (((tally.files == 0U) && (tally.folders == 0U)) || (item == nullptr)) {
                continue;
            }
            totals_->by_item.push_back(ItemTotal{item->id, item->name, item->group, tally});
        }
        std::sort(totals_->by_item.begin(), totals_->by_item.end(), [](const ItemTotal& left, const ItemTotal& right) {
            return (left.tally.bytes != right.tally.bytes) ? (left.tally.bytes > right.tally.bytes)
                                                           : (left.id < right.id);
        });
    }

private:
    struct Frame final {
        std::string path;
        CategoryCursor cursor;
    };

    [[nodiscard]] static FileKind kind_of_file(const platform::TreeEntry& entry, const std::string& path) {
        const std::optional<FileKind> by_name{kind_by_name(entry.name)};
        if (by_name.has_value()) {
            return *by_name;
        }
        if (entry.size == 0U) {
            return FileKind::kOther;
        }
        const Expected<std::string> head{platform::read_head(path, 4U)};
        return head.has_value() ? kind_by_head(head.value()) : FileKind::kOther;
    }

    void report(const platform::TreeEntry& entry, const std::string& path, const FileKind kind,
                const std::int64_t item_index, const bool counted, const std::string_view note) {
        const core::Item* const item{index_->item(item_index)};
        ListEntry listed{};
        listed.path = path;
        listed.type = entry.kind;
        listed.kind = kind;
        listed.category = category_key(item);
        listed.item = item;
        listed.size = entry.size;
        listed.bytes = entry.bytes;
        listed.counted = counted;
        listed.note = note;
        const bool folder{entry.kind == platform::EntryKind::kFolder};
        const std::uint64_t bytes{(folder || !counted) ? 0U : entry.bytes};
        const std::array<Tally*, 4U> places{
            &totals_->all,
            &totals_->by_category[(item == nullptr) ? core::kAllGroups.size() : group_index(item->group)],
            &totals_->by_kind[static_cast<std::size_t>(kind)],
            (item_index >= 0) ? &item_tallies_[static_cast<std::size_t>(item_index)] : nullptr};
        for (Tally* const place : places) {
            if (place != nullptr) {
                (folder ? place->folders : place->files) += 1U;
                place->bytes += bytes;
            }
        }
        if (options_->on_entry) {
            options_->on_entry(listed);
        }
    }

    const CategoryIndex* index_;
    const ListOptions* options_;
    Totals* totals_;
    std::vector<Frame> frames_;
    std::vector<Tally> item_tallies_;
    std::set<std::pair<std::uint64_t, std::uint64_t>> linked_;
};

}  // namespace

std::string_view kind_key(const FileKind kind) noexcept {
    constexpr std::array<std::string_view, kKindCount> kKeys{"folder", "document", "image",      "video",
                                                             "audio",  "archive",  "disk-image", "program",
                                                             "script", "code",     "log-temp",   "other"};
    return kKeys[static_cast<std::size_t>(kind)];
}

std::string_view kind_title(const FileKind kind) noexcept {
    const std::array<std::string_view, kKindCount> titles{
        tr("Folder"),     tr("Document"), tr("Image"),  tr("Video"), tr("Audio"),       tr("Archive"),
        tr("Disk image"), tr("Program"),  tr("Script"), tr("Code"),  tr("Log or temp"), tr("Other")};
    return titles[static_cast<std::size_t>(kind)];
}

std::optional<FileKind> kind_by_name(const std::string_view name) noexcept {
    if (!name.empty() && (name.back() == '~')) {
        return FileKind::kLogOrTemp;  // an editor's backup
    }
    std::string_view base{name};
    // Version numbers after the extension are skipped (libc.so.6, syslog.log.1): at most kMaxVersionParts of them.
    for (std::size_t pass{0U}; pass < kMaxVersionParts; ++pass) {
        if (!has_extension(base)) {
            return std::nullopt;
        }
        const std::size_t dot{base.rfind('.')};
        const std::string_view extension{base.substr(dot + 1U)};
        if (!all_digits(extension)) {
            return kind_of_extension(extension);
        }
        const std::string_view rest{base.substr(0U, dot)};
        if (!has_extension(rest)) {
            return std::nullopt;  // python3.8: no real extension
        }
        base = rest;
    }
    return FileKind::kOther;
}

FileKind kind_by_head(const std::string_view head) noexcept {
    FileKind kind{FileKind::kOther};
    if ((head.size() >= 4U) && (head.substr(0U, 4U) == std::string_view{"\x7f"
                                                                        "ELF"})) {
        kind = FileKind::kProgram;
    } else if ((head.size() >= 2U) && (head[0U] == '#') && (head[1U] == '!')) {
        kind = FileKind::kScript;
    } else {
        // Anything else is not told apart by its first bytes.
    }
    return kind;
}

CategoryIndex::CategoryIndex(const std::vector<core::Item>& items, const std::vector<core::TargetUser>& users)
    : items_{&items} {
    for (std::size_t position{0U}; position < items.size(); ++position) {
        const core::Item& item{items[position]};
        if (item.group == core::Group::kReference) {
            continue;
        }
        for (const std::string& expanded : core::expanded_item_paths(item, users)) {
            Pattern pattern{};
            pattern.item = static_cast<std::uint32_t>(position);
            for (const std::string_view component : core::guards_detail::split_components(expanded)) {
                if (component == "**") {
                    break;  // matches any depth: what is above it is all that can be compared
                }
                pattern.components.emplace_back(component);
            }
            if (!pattern.components.empty()) {
                patterns_.push_back(std::move(pattern));
            }
        }
    }
}

CategoryCursor CategoryIndex::start() const {
    CategoryCursor cursor{};
    cursor.active.reserve(patterns_.size());
    for (std::size_t position{0U}; position < patterns_.size(); ++position) {
        cursor.active.push_back(static_cast<std::uint32_t>(position));
    }
    return cursor;
}

CategoryCursor CategoryIndex::descend(const CategoryCursor& parent, const std::string_view component) const {
    CategoryCursor cursor{};
    cursor.depth = parent.depth + 1U;
    cursor.item = step(parent, component, &cursor.active);
    return cursor;
}

std::int64_t CategoryIndex::classify(const CategoryCursor& parent, const std::string_view component) const {
    return step(parent, component, nullptr);
}

std::int64_t CategoryIndex::step(const CategoryCursor& parent, const std::string_view component,
                                 std::vector<std::uint32_t>* const active) const {
    std::int64_t item{parent.item};
    bool covered_here{false};
    for (const std::uint32_t position : parent.active) {
        const Pattern& pattern{patterns_[position]};
        if (!core::guards_detail::component_matches(pattern.components[parent.depth], component)) {
            continue;
        }
        if (pattern.components.size() == (parent.depth + 1U)) {
            // Covers the entry; longer than any pattern that covered its folder, so more specific. The first of
            // several of the same length wins.
            if (!covered_here) {
                item = static_cast<std::int64_t>(pattern.item);
                covered_here = true;
            }
        } else if (active != nullptr) {
            active->push_back(position);
        } else {
            // Only the covering item is wanted.
        }
    }
    return item;
}

const core::Item* CategoryIndex::item(const std::int64_t index) const noexcept {
    return ((index >= 0) && (static_cast<std::size_t>(index) < items_->size()))
               ? &(*items_)[static_cast<std::size_t>(index)]
               : nullptr;
}

std::string_view category_key(const core::Item* const item) noexcept {
    return (item == nullptr) ? std::string_view{"none"} : core::group_name(item->group);
}

std::string_view category_key_at(const std::size_t index) noexcept {
    return (index < core::kAllGroups.size()) ? core::group_name(core::kAllGroups[index]) : std::string_view{"none"};
}

takt::Status list_all(const std::string_view path, const CategoryIndex& index, const ListOptions& options,
                      Totals& totals) {
    totals = Totals{};
    ListVisitor visitor{index, options, totals};
    platform::TreeWalkOptions walk{};
    walk.max_depth = options.max_depth;
    walk.cancel = options.cancel;
    walk.on_folder = options.on_folder;
    platform::TreeWalkStats stats{};
    const takt::Status status{platform::walk_tree(path, walk, visitor, stats)};
    visitor.finish();
    totals.errors = stats.errors;
    totals.cancelled = stats.cancelled;
    return status;
}

}  // namespace house::list_all
