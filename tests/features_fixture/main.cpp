// Prints the names the registered features added, in order, so the test can compare them: the commands, then the
// engine extensions.
#include <cstdio>

#include "cli/cli_context.hpp"
#include "core/registry/registry.hpp"

int main() {
    house::cli::CliContext context{};
    const takt::Status status{house::cli::register_feature_commands(context)};
    for (const std::string& name : context.names) {
        std::printf("%s ", name.c_str());
    }
    house::core::Registries registries{};
    const takt::Status engine{house::core::register_feature_extensions(registries)};
    for (const std::string& name : registries.names) {
        std::printf("%s ", name.c_str());
    }
    std::printf("status=%d,%d\n", static_cast<int>(status), static_cast<int>(engine));
    return 0;
}
