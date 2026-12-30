#include "catalog/editors.hpp"

#include <array>
#include <map>
#include <utility>

#include "catalog/versions.hpp"
#include "core/json_text.hpp"
#include "core/model/item_builder.hpp"
#include "core/store/atomic_file.hpp"
#include "platform/expected.hpp"
#include "platform/glob.hpp"
#include "platform/paths.hpp"
#include "takt/json/json_reader.hpp"

namespace house::catalog {

namespace {

constexpr std::size_t kMaxListFile{std::size_t{16U} << 20U};

struct Editor final {
    std::string_view id_part;
    std::string_view name;
    std::string_view folder;  ///< relative to the home
    std::string_view process;
};

constexpr std::array<Editor, 4U> kEditors{{
    {"vscode", "VS Code", ".vscode/extensions", "code"},
    {"vscodium", "VSCodium", ".vscode-oss/extensions", "codium"},
    {"cursor", "Cursor", ".cursor/extensions", "cursor"},
    {"vscode-server", "VS Code Server", ".vscode-server/extensions", ""},
}};

/// @return the names of the entries of @p folder (not hidden), without names a pattern would read as wildcards.
[[nodiscard]] std::vector<std::string> entries_of(const std::string& folder) {
    std::vector<std::string> names{};
    const Expected<std::vector<std::string>> found{platform::expand_glob(platform::join_path(folder, "*"))};
    if (found.has_value()) {
        for (const std::string& path : found.value()) {
            const std::string_view name{platform::name_of(path)};
            if (!platform::has_wildcard(name)) {
                names.emplace_back(name);
            }
        }
    }
    return names;
}

[[nodiscard]] core::ItemOwner owner_of(const core::TargetUser& user) {
    core::ItemOwner owner{};
    owner.user = user.account.name;
    owner.uid = user.account.uid;
    owner.gid = user.account.gid;
    owner.home = user.environment.home;
    return owner;
}

}  // namespace

std::set<std::string, std::less<>> installed_extensions(const std::string_view json) {
    std::set<std::string, std::less<>> installed{};
    takt::JsonReader reader{core::json_span(json)};
    const takt::Status status{takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        static_cast<void>(index);
        return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
            takt::Status member{takt::Status::kOk};
            if (core::json_name_is(name, "relativeLocation")) {
                std::string location{};
                member = core::read_json_string(reader, location);
                if (takt::is_ok(member)) {
                    installed.insert(std::move(location));
                }
            } else {
                member = reader.skip_value();
            }
            return member;
        });
    })};
    if (!takt::is_ok(status)) {
        installed.clear();
    }
    return installed;
}

std::set<std::string, std::less<>> obsolete_extensions(const std::string_view json) {
    std::set<std::string, std::less<>> obsolete{};
    takt::JsonReader reader{core::json_span(json)};
    const takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        bool marked{false};
        const takt::Status member{reader.read_bool(marked)};
        if (takt::is_ok(member) && marked) {
            obsolete.emplace(name.data(), name.size());
        }
        return member;
    })};
    if (!takt::is_ok(status)) {
        obsolete.clear();
    }
    return obsolete;
}

std::vector<std::string> old_extension_folders(const std::vector<std::string>& names,
                                               const std::set<std::string, std::less<>>& installed,
                                               const std::set<std::string, std::less<>>& obsolete) {
    // The newest version of each extension id.
    std::map<std::string, std::vector<std::uint64_t>, std::less<>> newest{};
    for (const std::string& name : names) {
        const ExtensionFolder folder{parse_extension_folder(name)};
        if (folder.id.empty()) {
            continue;
        }
        const auto found{newest.find(folder.id)};
        if ((found == newest.end()) || version_less(found->second, folder.version)) {
            newest[folder.id] = folder.version;
        }
    }
    std::vector<std::string> old{};
    for (const std::string& name : names) {
        if (installed.find(name) != installed.end()) {
            continue;
        }
        const ExtensionFolder folder{parse_extension_folder(name)};
        const bool older{!folder.id.empty() && version_less(folder.version, newest[folder.id])};
        if (older || (obsolete.find(name) != obsolete.end())) {
            old.push_back(name);
        }
    }
    return old;
}

std::vector<std::string> old_product_folders(const std::vector<std::string>& names) {
    std::map<std::string, std::vector<std::uint64_t>, std::less<>> newest{};
    for (const std::string& name : names) {
        const ProductFolder folder{parse_product_folder(name)};
        if (folder.product.empty()) {
            continue;
        }
        const auto found{newest.find(folder.product)};
        if ((found == newest.end()) || version_less(found->second, folder.version)) {
            newest[folder.product] = folder.version;
        }
    }
    std::vector<std::string> old{};
    for (const std::string& name : names) {
        const ProductFolder folder{parse_product_folder(name)};
        if (!folder.product.empty() && version_less(folder.version, newest[folder.product])) {
            old.push_back(name);
        }
    }
    return old;
}

void ExtensionVersionsProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    for (const core::TargetUser& user : context.users) {
        for (const Editor& editor : kEditors) {
            const std::string folder{platform::join_path(user.environment.home, editor.folder)};
            const std::vector<std::string> names{entries_of(folder)};
            if (names.empty()) {
                continue;
            }
            const Expected<std::string> list{
                core::read_small_file(platform::join_path(folder, "extensions.json"), kMaxListFile)};
            const Expected<std::string> marks{
                core::read_small_file(platform::join_path(folder, ".obsolete"), kMaxListFile)};
            const std::vector<std::string> old{old_extension_folders(
                names, list.has_value() ? installed_extensions(list.value()) : std::set<std::string, std::less<>>{},
                marks.has_value() ? obsolete_extensions(marks.value()) : std::set<std::string, std::less<>>{})};
            if (old.empty()) {
                continue;
            }
            core::ItemBuilder builder{"editor." + std::string{editor.id_part} + ".old-extensions",
                                      std::string{editor.name} + ": old extension versions", core::Group::kSafe};
            builder
                .description("Versions of extensions that " + std::string{editor.name} +
                             " replaced by newer ones, or marked for removal itself. The versions in use are "
                             "kept.")
                .tag("editor")
                .action("delete")
                .probe("size")
                .checked_by_default(true);
            if (!editor.process.empty()) {
                builder.guard_process(std::string{editor.process});
            }
            for (const std::string& name : old) {
                builder.path(platform::join_path(folder, name));
            }
            sink.add(builder.owned_by(owner_of(user)).take());
        }
    }
}

void JetBrainsProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    for (const core::TargetUser& user : context.users) {
        const std::string caches{platform::join_path(user.environment.cache_home, "JetBrains")};
        const std::string data{platform::join_path(user.environment.data_home, "JetBrains")};
        const std::vector<std::string> in_caches{entries_of(caches)};
        const std::vector<std::string> in_data{entries_of(data)};
        // The newest version of a product counts wherever it is, so both folders are compared together.
        std::set<std::string, std::less<>> names{in_caches.begin(), in_caches.end()};
        names.insert(in_data.begin(), in_data.end());
        const std::vector<std::string> old{old_product_folders(std::vector<std::string>{names.begin(), names.end()})};
        if (old.empty()) {
            continue;
        }
        core::ItemBuilder builder{"ide.jetbrains.old-versions", "JetBrains IDEs: older versions",
                                  core::Group::kDeveloper};
        builder
            .description(
                "Caches, logs and plugins of JetBrains IDE versions older than the newest one of the same "
                "product (IntelliJ IDEA, PyCharm, CLion...). Their settings in ~/.config/JetBrains are kept. "
                "Opening such an old version again rebuilds its caches.")
            .tag("ide")
            .action("delete")
            .probe("size");
        const std::set<std::string, std::less<>> cache_set{in_caches.begin(), in_caches.end()};
        const std::set<std::string, std::less<>> data_set{in_data.begin(), in_data.end()};
        for (const std::string& name : old) {
            if (cache_set.find(name) != cache_set.end()) {
                builder.path(platform::join_path(caches, name));
            }
            if (data_set.find(name) != data_set.end()) {
                builder.path(platform::join_path(data, name));
            }
        }
        sink.add(builder.owned_by(owner_of(user)).take());
    }
}

}  // namespace house::catalog
