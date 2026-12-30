#include "cli/store_support.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cstdint>

#include "cli/file_edit.hpp"
#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "platform/environment.hpp"
#include "platform/interactive.hpp"
#include "platform/spawn.hpp"
#include "platform/users.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kMaxFileBytes{std::size_t{4U} << 20U};
constexpr mode_t kUserFileMode{0600};
constexpr mode_t kSystemFileMode{0644};
constexpr mode_t kSystemFolderMode{0755};

[[nodiscard]] std::string folder_of(const std::string& file) {
    const std::size_t slash{file.rfind('/')};
    if (slash == std::string::npos) {
        return std::string{};
    }
    return (slash == 0U) ? std::string{"/"} : file.substr(0U, slash);
}

/// The editor to start: $VISUAL or $EDITOR, else nano, else vi. @p arguments gets the program and its arguments.
[[nodiscard]] takt::Status find_editor(std::vector<std::string>& arguments) {
    const platform::Variables variables{platform::process_variables()};
    const auto value = [&variables](const char* const name) {
        const auto found = variables.find(name);
        return (found == variables.end()) ? std::string{} : found->second;
    };
    std::vector<std::string> words{split_command(choose_editor(value("VISUAL"), value("EDITOR")))};
    takt::Status status{takt::Status::kOk};
    if (!words.empty()) {
        const Expected<std::string> program{platform::find_program(words.front())};
        if (program.has_value()) {
            words.front() = program.value();
        } else {
            status = takt::Status::kNotFound;
        }
    } else {
        status = takt::Status::kNotFound;
        for (const char* const name : {"nano", "vi"}) {
            const Expected<std::string> program{platform::find_program(name)};
            if (program.has_value()) {
                words = {program.value()};
                status = takt::Status::kOk;
                break;
            }
        }
    }
    if (takt::is_ok(status)) {
        arguments = std::move(words);
    }
    return status;
}

/// Reads one `--option` token into @p arguments. @return kOk, or kInvalidArgument with @p error.
[[nodiscard]] takt::Status read_option(const std::string_view token, const SimpleSpec& spec, SimpleArguments& arguments,
                                       std::string& error) {
    takt::Status status{takt::Status::kOk};
    const bool is_json{spec.json && (token == "--json")};
    const bool is_last{spec.last && (token.substr(0U, 7U) == "--last=")};
    if (is_json && !arguments.json) {
        arguments.json = true;
    } else if (is_last && !arguments.has_last) {
        arguments.has_last = true;
        arguments.last_text = std::string{token.substr(7U)};
    } else {
        if (is_json || is_last) {
            error = fill(tr("{0} is given twice"), {token.substr(0U, token.find('='))});
        } else {
            error = fill(tr("unknown option {0}"), {token});
        }
        status = takt::Status::kInvalidArgument;
    }
    return status;
}

}  // namespace

takt::Status parse_simple_arguments(const takt::Span<const std::string_view> tokens, const SimpleSpec& spec,
                                    SimpleArguments& arguments, std::string& error) {
    bool options_allowed{true};
    takt::Status status{takt::Status::kOk};
    for (std::size_t index{0U}; takt::is_ok(status) && (index < tokens.size()); ++index) {
        const std::string_view token{tokens[index]};
        if (options_allowed && (token == "--")) {
            options_allowed = false;
        } else if (options_allowed && (token.size() > 2U) && (token.substr(0U, 2U) == "--")) {
            status = read_option(token, spec, arguments, error);
        } else {
            arguments.positionals.emplace_back(token);
        }
    }
    if (takt::is_ok(status) && (arguments.positionals.size() > spec.max_positionals)) {
        error = std::string{(spec.max_positionals == 0U) ? tr("it takes no arguments") : tr("too many arguments")};
        status = takt::Status::kInvalidArgument;
    }
    if (takt::is_ok(status) && (arguments.positionals.size() < spec.min_positionals)) {
        error = std::string{tr("an argument is missing")};
        status = takt::Status::kInvalidArgument;
    }
    return status;
}

takt::Status write_store_file(const std::string& file, const std::string_view content, const bool system) {
    takt::Status status{takt::Status::kOk};
    if (system) {
        const std::string folder{folder_of(file)};
        const Expected<core::FileDescriptor> existing{core::open_folder(folder, false)};
        if (!existing.has_value() && (existing.status() == takt::Status::kNotFound)) {
            status = core::ensure_folder(folder);
            if (takt::is_ok(status)) {
                // ensure_folder makes folders private; everyone reads the system's files.
                const Expected<core::FileDescriptor> made{core::open_folder(folder, false)};
                if (made.has_value()) {
                    const int result{::fchmod(made.value().get(), kSystemFolderMode)};
                    if (result != 0) {
                        status = takt::Status::kSystemError;
                    }
                }
            }
        }
    }
    if (takt::is_ok(status)) {
        status = core::write_file_atomically(file, content, system ? kSystemFileMode : kUserFileMode);
    }
    return status;
}

takt::Status edit_store_file(const CliContext& context, const std::string& file, const std::string_view initial,
                             const bool system) {
    if (!context.terminal.input || !context.terminal.output) {
        context.error(fill(tr("error: edit needs a terminal; edit {0} with your own tool instead"), {file}));
        return takt::Status::kInvalidArgument;
    }
    const Expected<std::string> existing{core::read_small_file(file, kMaxFileBytes)};
    if (!existing.has_value() && (existing.status() == takt::Status::kNotFound)) {
        const takt::Status made{write_store_file(file, initial, system)};
        if (!takt::is_ok(made)) {
            context.error(fill(tr("error: {0} cannot be created"), {file}));
            return made;
        }
    } else if (!existing.has_value()) {
        context.error(fill(tr("error: {0} cannot be read"), {file}));
        return takt::Status::kSystemError;
    } else {
        // It exists.
    }
    const Expected<std::uint32_t> owner{platform::file_owner(file)};
    if (!owner.has_value()) {
        context.error(fill(tr("error: {0} is not a regular file"), {file}));
        return takt::Status::kInvalidArgument;
    }
    const platform::Identity identity{platform::current_identity()};
    if (identity.is_root() && (owner.value() != 0U)) {
        context.error(fill(tr("error: {0} belongs to someone else; root does not edit it"), {file}));
        return takt::Status::kPermissionDenied;
    }
    std::vector<std::string> command{};
    if (!takt::is_ok(find_editor(command))) {
        context.error(tr("error: no editor found: set $EDITOR (nano and vi were not found either)"));
        return takt::Status::kNotFound;
    }
    command.push_back(file);
    // The person at the terminal decides how long the editor runs: it is not bounded by a deadline.
    const Expected<int> result{platform::run_interactive(command)};
    if (!result.has_value()) {
        context.error(fill(tr("error: the editor {0} could not be started"), {command.front()}));
        return takt::Status::kSystemError;
    }
    if (result.value() != 0) {
        context.error(fill(tr("error: the editor ended with status {0}"), {std::to_string(result.value())}));
        return takt::Status::kSystemError;
    }
    return takt::Status::kOk;
}

}  // namespace house::cli
