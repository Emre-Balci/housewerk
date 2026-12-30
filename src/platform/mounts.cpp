#include "platform/mounts.hpp"

#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

#include "platform/paths.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"
#include "takt/protocol/text.hpp"

namespace house::platform {

namespace {

/// Container hosts can have thousands of mounts; 16 MiB holds about 100,000 lines.
constexpr std::size_t kMaxMountinfoBytes{std::size_t{16U} * 1024U * 1024U};
constexpr std::size_t kMaxVersionBytes{4096U};

struct KindEntry final {
    std::string_view type;
    FsKind kind;
};

// The known types. FUSE types not listed here ("fuse.<name>") are foreign: a FUSE file system can be anything.
constexpr std::array<KindEntry, 69U> kKinds{{
    {"ext2", FsKind::kLocal},        {"ext3", FsKind::kLocal},         {"ext4", FsKind::kLocal},
    {"xfs", FsKind::kLocal},         {"btrfs", FsKind::kLocal},        {"zfs", FsKind::kLocal},
    {"f2fs", FsKind::kLocal},        {"bcachefs", FsKind::kLocal},     {"jfs", FsKind::kLocal},
    {"reiserfs", FsKind::kLocal},    {"nilfs2", FsKind::kLocal},       {"ntfs", FsKind::kLocal},
    {"ntfs3", FsKind::kLocal},       {"vfat", FsKind::kLocal},         {"msdos", FsKind::kLocal},
    {"exfat", FsKind::kLocal},       {"hfsplus", FsKind::kLocal},      {"fuseblk", FsKind::kLocal},
    {"tmpfs", FsKind::kTemporary},   {"ramfs", FsKind::kTemporary},    {"squashfs", FsKind::kImage},
    {"iso9660", FsKind::kImage},     {"erofs", FsKind::kImage},        {"udf", FsKind::kImage},
    {"cramfs", FsKind::kImage},      {"overlay", FsKind::kOverlay},    {"aufs", FsKind::kOverlay},
    {"nfs", FsKind::kNetwork},       {"nfs4", FsKind::kNetwork},       {"cifs", FsKind::kNetwork},
    {"smb3", FsKind::kNetwork},      {"smbfs", FsKind::kNetwork},      {"ceph", FsKind::kNetwork},
    {"glusterfs", FsKind::kNetwork}, {"afs", FsKind::kNetwork},        {"ncpfs", FsKind::kNetwork},
    {"davfs", FsKind::kNetwork},     {"fuse.sshfs", FsKind::kNetwork}, {"fuse.rclone", FsKind::kNetwork},
    {"fuse.s3fs", FsKind::kNetwork}, {"9p", FsKind::kForeign},         {"drvfs", FsKind::kForeign},
    {"virtiofs", FsKind::kForeign},  {"vboxsf", FsKind::kForeign},     {"vmhgfs", FsKind::kForeign},
    {"prl_fs", FsKind::kForeign},    {"proc", FsKind::kPseudo},        {"sysfs", FsKind::kPseudo},
    {"devtmpfs", FsKind::kPseudo},   {"devpts", FsKind::kPseudo},      {"cgroup", FsKind::kPseudo},
    {"cgroup2", FsKind::kPseudo},    {"debugfs", FsKind::kPseudo},     {"tracefs", FsKind::kPseudo},
    {"securityfs", FsKind::kPseudo}, {"pstore", FsKind::kPseudo},      {"bpf", FsKind::kPseudo},
    {"configfs", FsKind::kPseudo},   {"fusectl", FsKind::kPseudo},     {"mqueue", FsKind::kPseudo},
    {"hugetlbfs", FsKind::kPseudo},  {"autofs", FsKind::kPseudo},      {"binfmt_misc", FsKind::kPseudo},
    {"efivarfs", FsKind::kPseudo},   {"rpc_pipefs", FsKind::kPseudo},  {"nsfs", FsKind::kPseudo},
    {"selinuxfs", FsKind::kPseudo},  {"nfsd", FsKind::kPseudo},        {"sockfs", FsKind::kPseudo},
}};

/// Undoes mountinfo's octal escapes (\040 space, \011 tab, \012 newline, \134 backslash).
[[nodiscard]] std::string unescape(const std::string_view text) {
    std::string out{};
    out.reserve(text.size());
    std::size_t index{0U};
    while (index < text.size()) {
        const bool escape{(text[index] == '\\') && ((index + 3U) < text.size()) && (text[index + 1U] >= '0') &&
                          (text[index + 1U] <= '3') && (text[index + 2U] >= '0') && (text[index + 2U] <= '7') &&
                          (text[index + 3U] >= '0') && (text[index + 3U] <= '7')};
        if (escape) {
            const int value{((text[index + 1U] - '0') * 64) + ((text[index + 2U] - '0') * 8) +
                            (text[index + 3U] - '0')};
            out += static_cast<char>(value);
            index += 4U;
        } else {
            out += text[index];
            ++index;
        }
    }
    return out;
}

/// Splits @p line at spaces into @p fields. @return how many (at most fields.size()).
[[nodiscard]] std::size_t split_spaces(const std::string_view line, std::vector<std::string_view>& fields) {
    fields.clear();
    std::size_t index{0U};
    while (index < line.size()) {
        const std::size_t end{std::min(line.find(' ', index), line.size())};
        if (end > index) {
            fields.push_back(line.substr(index, end - index));
        }
        index = end + 1U;
    }
    return fields.size();
}

template <typename T>
[[nodiscard]] takt::Result<T> number(const std::string_view text) noexcept {
    return takt::parse_unsigned<T>(takt::Span<const char>{text.data(), text.size()});
}

[[nodiscard]] bool has_option(const std::string_view options, const std::string_view option) noexcept {
    std::size_t index{0U};
    bool found{false};
    while ((index <= options.size()) && !found) {
        const std::size_t end{std::min(options.find(',', index), options.size())};
        found = (options.substr(index, end - index) == option);
        index = end + 1U;
    }
    return found;
}

/// Parses one mountinfo line:
///   36 35 98:0 /mnt1 /mnt2 rw,noatime master:1 - ext3 /dev/root rw,errors=continue
///   id parent major:minor root mount-point options [optional fields...] - type source super-options
[[nodiscard]] bool parse_line(const std::string_view line, std::vector<std::string_view>& fields, Mount& mount) {
    const std::size_t count{split_spaces(line, fields)};
    const auto separator{std::find(fields.begin(), fields.end(), std::string_view{"-"})};
    const std::size_t dash{static_cast<std::size_t>(separator - fields.begin())};
    // Six fields before the separator, then the type and the source; the super options may be missing.
    if ((dash < 6U) || ((dash + 2U) >= count)) {
        return false;
    }
    const takt::Result<std::uint32_t> id{number<std::uint32_t>(fields[0U])};
    const takt::Result<std::uint32_t> parent{number<std::uint32_t>(fields[1U])};
    const std::string_view numbers{fields[2U]};
    const std::size_t colon{numbers.find(':')};
    if (!id.has_value() || !parent.has_value() || (colon == std::string_view::npos)) {
        return false;
    }
    // Not `major`/`minor`: musl defines those names (and makedev) as macros.
    const takt::Result<std::uint32_t> device_major{number<std::uint32_t>(numbers.substr(0U, colon))};
    const takt::Result<std::uint32_t> device_minor{number<std::uint32_t>(numbers.substr(colon + 1U))};
    if (!device_major.has_value() || !device_minor.has_value()) {
        return false;
    }
    mount.id = id.value();
    mount.parent_id = parent.value();
    // NOLINTNEXTLINE(hicpp-signed-bitwise): makedev is a macro of the C library (musl, glibc), not ours
    mount.device = makedev(device_major.value(), device_minor.value());
    mount.root = unescape(fields[3U]);
    mount.mount_point = unescape(fields[4U]);
    mount.type = unescape(fields[dash + 1U]);
    mount.source = unescape(fields[dash + 2U]);
    const std::string_view super_options{((dash + 3U) < count) ? fields[dash + 3U] : std::string_view{}};
    mount.read_only = has_option(fields[5U], "ro") || has_option(super_options, "ro");
    mount.kind = classify_fs_type(mount.type);
    return true;
}

[[nodiscard]] std::string read_regular_file(const std::string& path, const std::size_t limit) {
    std::string text(limit, '\0');
    const takt::Result<std::size_t> read{
        takt::read_text_file(path.c_str(), takt::Span<char>{text.data(), text.size()})};
    text.resize(read.value_or(0U));
    return text;
}

}  // namespace

FsKind classify_fs_type(const std::string_view type) noexcept {
    FsKind kind{FsKind::kUnknown};
    const auto* const found{std::find_if(kKinds.begin(), kKinds.end(),
                                         [type](const KindEntry& entry) noexcept { return entry.type == type; })};
    if (found != kKinds.end()) {
        kind = found->kind;
    } else if ((type == "fuse") || (type.substr(0U, 5U) == "fuse.")) {
        kind = FsKind::kForeign;
    } else {
        // Unknown: not walkable.
    }
    return kind;
}

bool is_walkable(const FsKind kind) noexcept {
    return (kind == FsKind::kLocal) || (kind == FsKind::kTemporary);
}

std::string_view to_string(const FsKind kind) noexcept {
    std::string_view text{"unknown"};
    switch (kind) {
        case FsKind::kLocal:
            text = "local";
            break;
        case FsKind::kTemporary:
            text = "temporary";
            break;
        case FsKind::kImage:
            text = "image";
            break;
        case FsKind::kOverlay:
            text = "overlay";
            break;
        case FsKind::kNetwork:
            text = "network";
            break;
        case FsKind::kForeign:
            text = "foreign";
            break;
        case FsKind::kPseudo:
            text = "pseudo";
            break;
        case FsKind::kUnknown:
        default:
            text = "unknown";
            break;
    }
    return text;
}

std::vector<Mount> parse_mountinfo(const std::string_view text) {
    std::vector<Mount> mounts{};
    std::vector<std::string_view> fields{};
    std::size_t index{0U};
    while (index < text.size()) {
        const std::size_t end{std::min(text.find('\n', index), text.size())};
        const std::string_view line{text.substr(index, end - index)};
        index = end + 1U;
        Mount mount{};
        if (parse_line(line, fields, mount)) {
            mounts.push_back(std::move(mount));
        }
    }
    return mounts;
}

Expected<std::vector<Mount>> read_mounts(const SystemRoots& roots) {
    std::vector<Mount> mounts{
        parse_mountinfo(read_regular_file(roots.path("/proc/self/mountinfo"), kMaxMountinfoBytes))};
    return mounts.empty() ? Expected<std::vector<Mount>>::failure(takt::Status::kNotFound)
                          : Expected<std::vector<Mount>>::success(std::move(mounts));
}

const Mount* mount_of(const std::vector<Mount>& mounts, const std::string_view path) noexcept {
    const Mount* best{nullptr};
    for (const Mount& mount : mounts) {
        // ">=": of mounts at the same point, the later one covers the earlier.
        if (is_inside(path, mount.mount_point) &&
            ((best == nullptr) || (mount.mount_point.size() >= best->mount_point.size()))) {
            best = &mount;
        }
    }
    return best;
}

std::vector<Mount> local_file_systems(const std::vector<Mount>& mounts) {
    std::vector<Mount> found{};
    for (const Mount& mount : mounts) {
        if (mount.kind != FsKind::kLocal) {
            continue;
        }
        const auto same{std::find_if(found.begin(), found.end(),
                                     [&mount](const Mount& other) noexcept { return other.device == mount.device; })};
        if (same == found.end()) {
            found.push_back(mount);
        } else {
            const bool whole{mount.root == "/"};
            const bool better{
                (whole && (same->root != "/")) ||
                ((whole == (same->root == "/")) && (mount.mount_point.size() < same->mount_point.size()))};
            if (better) {
                *same = mount;
            }
        }
    }
    std::sort(found.begin(), found.end(),
              [](const Mount& left, const Mount& right) noexcept { return left.mount_point < right.mount_point; });
    return found;
}

takt::Result<Space> space_of(const std::string_view path) noexcept {
    std::vector<char> buffer(4096U);
    takt::Result<Space> result{takt::Result<Space>::failure(takt::Status::kInvalidArgument)};
    if (path.size() < buffer.size()) {
        std::copy(path.begin(), path.end(), buffer.begin());
        struct statvfs info{};
        if (::statvfs(buffer.data(), &info) == 0) {
            Space space{};
            space.total = std::uint64_t{info.f_blocks} * info.f_frsize;
            space.free = std::uint64_t{info.f_bfree} * info.f_frsize;
            space.available = std::uint64_t{info.f_bavail} * info.f_frsize;
            result = takt::Result<Space>::success(space);
        } else {
            result = takt::Result<Space>::failure(takt::Status::kSystemError);
        }
    }
    return result;
}

takt::Result<std::uint64_t> device_of(const std::string_view path) noexcept {
    std::vector<char> buffer(4096U);
    takt::Result<std::uint64_t> result{takt::Result<std::uint64_t>::failure(takt::Status::kInvalidArgument)};
    if (path.size() < buffer.size()) {
        std::copy(path.begin(), path.end(), buffer.begin());
        struct stat info{};
        result = (::lstat(buffer.data(), &info) == 0) ? takt::Result<std::uint64_t>::success(info.st_dev)
                                                      : takt::Result<std::uint64_t>::failure(takt::Status::kNotFound);
    }
    return result;
}

bool is_wsl(const SystemRoots& roots) {
    struct stat info{};
    bool wsl{::stat(roots.path("/proc/sys/fs/binfmt_misc/WSLInterop").c_str(), &info) == 0};
    if (!wsl) {
        std::string version{read_regular_file(roots.path("/proc/version"), kMaxVersionBytes)};
        std::transform(version.begin(), version.end(), version.begin(), [](const char character) noexcept {
            return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
        });
        wsl = version.find("microsoft") != std::string::npos;
    }
    return wsl;
}

}  // namespace house::platform
