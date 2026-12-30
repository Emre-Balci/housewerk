#include "catalog/tagged_caches.hpp"

#include <array>
#include <utility>
#include <vector>

#include "core/model/item_builder.hpp"
#include "core/store/atomic_file.hpp"
#include "platform/expected.hpp"
#include "platform/glob.hpp"
#include "platform/paths.hpp"

namespace house::catalog {

namespace {

/// Folders of ~/.cache that data/catalog/*.json names already (keep in step with those files).
constexpr std::array<std::string_view, 39U> kNamedElsewhere{"thumbnails",
                                                            "fontconfig",
                                                            "mesa_shader_cache",
                                                            "mesa_shader_cache_db",
                                                            "gstreamer-1.0",
                                                            "tracker3",
                                                            "nvidia",
                                                            "mozilla",
                                                            "google-chrome",
                                                            "chromium",
                                                            "BraveSoftware",
                                                            "vivaldi",
                                                            "opera",
                                                            "microsoft-edge",
                                                            "pip",
                                                            "yarn",
                                                            "composer",
                                                            "pypoetry",
                                                            "node",
                                                            "node-gyp",
                                                            "go-build",
                                                            "deno",
                                                            "uv",
                                                            "vcpkg",
                                                            "coursier",
                                                            "ccache",
                                                            "sccache",
                                                            "ms-playwright",
                                                            "puppeteer",
                                                            "Cypress",
                                                            "selenium",
                                                            "electron",
                                                            "electron-builder",
                                                            "vscode-cpptools",
                                                            "JetBrains",
                                                            "spotify",
                                                            "huggingface",
                                                            "torch",
                                                            "lm-studio"};
constexpr std::size_t kMaxTagBytes{4096U};
constexpr std::size_t kMaxIdPart{64U};

[[nodiscard]] bool named_elsewhere(const std::string_view name) noexcept {
    bool found{false};
    for (const std::string_view known : kNamedElsewhere) {
        if (known == name) {
            found = true;
            break;
        }
    }
    return found;
}

}  // namespace

bool is_cache_tag(const std::string_view text) noexcept {
    return text.substr(0U, kCacheDirSignature.size()) == kCacheDirSignature;
}

std::string id_part_of(const std::string_view name) {
    std::string part{};
    for (const char character : name) {
        if (part.size() >= kMaxIdPart) {
            break;
        }
        char mapped{'-'};
        if ((character >= 'A') && (character <= 'Z')) {
            mapped = static_cast<char>(character - 'A' + 'a');
        } else if (((character >= 'a') && (character <= 'z')) || ((character >= '0') && (character <= '9')) ||
                   (character == '_') || (character == '-')) {
            mapped = character;
        } else {
            // '-' for anything else, '.' included, so the id has no empty part.
        }
        part += mapped;
    }
    // An id part starts with a letter or digit.
    while (!part.empty() && ((part.front() == '-') || (part.front() == '_'))) {
        part.erase(0U, 1U);
    }
    return part;
}

void TaggedCachesProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    for (const core::TargetUser& user : context.users) {
        const std::string& cache_home{user.environment.cache_home};
        if (cache_home.empty()) {
            continue;
        }
        const Expected<std::vector<std::string>> folders{platform::expand_glob(platform::join_path(cache_home, "*"))};
        if (!folders.has_value()) {
            continue;
        }
        for (const std::string& folder : folders.value()) {
            const std::string_view name{platform::name_of(folder)};
            const std::string part{id_part_of(name)};
            if (named_elsewhere(name) || part.empty()) {
                continue;
            }
            const Expected<std::string> tag{
                core::read_small_file(platform::join_path(folder, "CACHEDIR.TAG"), kMaxTagBytes)};
            if (!tag.has_value() || !is_cache_tag(tag.value())) {
                continue;
            }
            core::ItemOwner owner{};
            owner.user = user.account.name;
            owner.uid = user.account.uid;
            owner.gid = user.account.gid;
            owner.home = user.environment.home;
            sink.add(core::ItemBuilder{"user.cache.tagged." + part, "Cache: " + std::string{name}, core::Group::kSafe}
                         .description("A folder in ~/.cache that marks itself as a cache (it holds a CACHEDIR.TAG): "
                                      "the program that made it can make it again. That program may start or work "
                                      "slower until it has.")
                         .tag("tagged-cache")
                         .action("delete-contents")
                         .probe("size")
                         .path("${XDG_CACHE_HOME}/" + std::string{name})
                         .owned_by(std::move(owner))
                         .take());
        }
    }
}

}  // namespace house::catalog
