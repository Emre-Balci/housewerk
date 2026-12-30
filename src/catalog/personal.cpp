#include "catalog/personal.hpp"

#include <string>
#include <vector>

#include "core/model/item_builder.hpp"
#include "platform/expected.hpp"
#include "platform/glob.hpp"
#include "platform/mounts.hpp"
#include "platform/paths.hpp"

namespace house::catalog {

void LostFoundProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    core::ItemBuilder builder{"personal.lost-found", "Recovered files (lost+found)", core::Group::kPersonal};
    builder
        .description(
            "Files and folders that fsck recovered from a damaged file system, kept in the lost+found folder "
            "of each disk (the folder itself stays). Their names are numbers, so look at what is there "
            "before you delete: it may be the only copy of something you lost. Deleted for good. Needs "
            "administrator rights to read.")
        .tag("recovered")
        .system_scope()
        .action("delete-contents")
        .probe("size")
        .checked_by_default(false);
    bool any{false};
    // local_file_systems: the disk file systems, each once (by device).
    for (const platform::Mount& mount : platform::local_file_systems(context.mounts)) {
        const std::string folder{platform::join_path(mount.mount_point, "lost+found")};
        // The folder is a literal path: the glob finds it when it exists.
        const Expected<std::vector<std::string>> found{platform::expand_glob(folder)};
        if (found.has_value() && !found.value().empty()) {
            builder.path(folder);
            any = true;
        }
    }
    if (any) {
        sink.add(builder.take());
    }
}

}  // namespace house::catalog
