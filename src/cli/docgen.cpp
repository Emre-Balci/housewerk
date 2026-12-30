// housewerk-docgen: writes the man page and the shell completions of `housewerk` from its command registry. Built and
// run by the build (CMakeLists.txt), never installed. It registers the commands, which only records names, texts and
// handlers: it runs no command, reads no file of the user and needs no privileges.
//
//   housewerk-docgen <output folder>      writes housewerk.1, housewerk.bash, _housewerk and housewerk.fish there

#include <fcntl.h>
#include <unistd.h>

#include <cstddef>

#include <string>
#include <string_view>
#include <vector>

#include "cli/all_commands.hpp"
#include "cli/cli_context.hpp"
#include "cli/doc_render.hpp"
#include "core/app_info.hpp"
#include "platform/output.hpp"
#include "takt/cli/command_line.hpp"

namespace {

/// A registry that keeps the texts of the commands and drops the handlers.
class RecordingRegistry final : public takt::CommandRegistry {
public:
    RecordingRegistry() noexcept = default;

    takt::Status add_command(takt::Command command) noexcept override {
        takt::Status status{takt::Status::kOk};
        if (command.name.empty() || (command.name == "help")) {
            status = takt::Status::kInvalidArgument;
        } else {
            for (std::size_t index{0U}; (index < docs_.size()) && takt::is_ok(status); ++index) {
                if (docs_[index].name == command.name) {
                    status = takt::Status::kAlreadyExists;
                }
            }
        }
        if (takt::is_ok(status)) {
            docs_.push_back(house::cli::make_command_doc(command.name, command.summary, command.usage));
        }
        return status;
    }

    [[nodiscard]] const std::vector<house::cli::CommandDoc>& docs() const noexcept {
        return docs_;
    }

private:
    std::vector<house::cli::CommandDoc> docs_;
};

/// Writes @p folder/@p name (a build output: made new each time).
[[nodiscard]] takt::Status write_output(const std::string& folder, const std::string_view name,
                                        const std::string_view text) {
    const std::string path{folder + "/" + std::string{name}};
    const int descriptor{::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644)};
    if (descriptor < 0) {
        return takt::Status::kSystemError;
    }
    const takt::Status status{house::platform::write_all(descriptor, text)};
    const int closed{::close(descriptor)};
    return ((closed == 0) ? status : takt::Status::kSystemError);
}

void say(const std::string_view text) noexcept {
    static_cast<void>(house::platform::write_all(STDERR_FILENO, text));
}

}  // namespace

int main(const int argc, const char* const* const argv) {
    if ((argc != 2) || (argv[1][0] == '\0')) {
        say("usage: housewerk-docgen OUTPUT_FOLDER\n");
        return 2;
    }
    RecordingRegistry registry{};
    house::cli::CliContext context{registry, false};
    if (!takt::is_ok(house::cli::register_all_commands(context, "housewerk"))) {
        say("housewerk-docgen: the commands could not be registered\n");
        return 1;
    }
    house::cli::DocSet docs{};
    docs.version = std::string{house::core::version()};
    docs.commands = registry.docs();

    const std::string folder{argv[1]};
    bool ok{takt::is_ok(write_output(folder, "housewerk.1", house::cli::render_man_page(docs)))};
    ok = ok && takt::is_ok(write_output(folder, "housewerk.bash", house::cli::render_bash_completion(docs)));
    ok = ok && takt::is_ok(write_output(folder, "_housewerk", house::cli::render_zsh_completion(docs)));
    ok = ok && takt::is_ok(write_output(folder, "housewerk.fish", house::cli::render_fish_completion(docs)));
    if (!ok) {
        say("housewerk-docgen: cannot write to the output folder\n");
        return 1;
    }
    return 0;
}
