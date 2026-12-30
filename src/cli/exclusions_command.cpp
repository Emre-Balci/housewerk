// `housewerk exclusions list|add|edit`: the paths and items the user keeps out of every clean.

#include <string>
#include <string_view>
#include <vector>

#include "cli/engine_setup.hpp"
#include "cli/file_edit.hpp"
#include "cli/store_commands.hpp"
#include "cli/store_support.hpp"
#include "core/guards/exclusions.hpp"
#include "core/json_text.hpp"
#include "core/store/atomic_file.hpp"
#include "core/text.hpp"
#include "platform/users.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kMaxExclusionsBytes{std::size_t{1U} << 20U};
[[nodiscard]] std::string_view usage_text() noexcept {
    return tr("list [--json] | add PATH|item:ID | edit");
}

/// One exclusions file and how to read its lines.
struct ExclusionsFile final {
    std::string file;
    bool system{false};
    platform::UserEnvironment environment;
    bool exists{false};
    core::Exclusions exclusions;
};

/// The file this run changes (the system's as root, the user's own otherwise) and the files `list` shows.
struct Targets final {
    std::vector<ExclusionsFile> files;  ///< files[0] is the one that `add` and `edit` change
};

[[nodiscard]] bool load_targets(const CliContext& context, Targets& targets) {
    std::unique_ptr<core::Session> session{open_session(core::SessionOptions{}, context)};
    if (session == nullptr) {
        return false;
    }
    const bool root{platform::current_identity().is_root()};
    ExclusionsFile main{};
    main.file = session->locations().exclusions_file;
    main.system = root;
    if (!root) {
        if (session->catalog().users.empty()) {
            context.error(tr("error: this account has no usable home folder"));
            return false;
        }
        main.environment = session->catalog().users.front().environment;
    }
    targets.files.push_back(std::move(main));
    if (!root) {
        // Read-only: the administrator's file applies to everyone.
        ExclusionsFile system{};
        system.file = core::system_locations(platform::SystemRoots{}).exclusions_file;
        system.system = true;
        targets.files.push_back(std::move(system));
    }
    return true;
}

/// Reads the file's lines. @return false (with a note) when it exists but cannot be read.
[[nodiscard]] bool read_file(const CliContext& context, ExclusionsFile& entry) {
    const Expected<std::string> text{core::read_small_file(entry.file, kMaxExclusionsBytes)};
    if (text.has_value()) {
        entry.exists = true;
        entry.exclusions = core::Exclusions::parse(text.value(), entry.environment);
    } else if (text.status() != takt::Status::kNotFound) {
        context.error(fill(tr("error: {0} cannot be read"), {entry.file}));
        return false;
    } else {
        // No file: no exclusions.
    }
    return true;
}

void write_strings(takt::JsonWriter& writer, const std::vector<std::string>& values) {
    writer.begin_array(takt::JsonLayout::kInline);
    for (const std::string& value : values) {
        writer.string(value);
    }
    writer.end_array();
}

[[nodiscard]] std::string list_json(const std::vector<ExclusionsFile>& files) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("files");
        writer.begin_array();
        for (const ExclusionsFile& entry : files) {
            writer.begin_object();
            writer.key("file");
            writer.string(entry.file);
            writer.key("scope");
            writer.string(entry.system ? "system" : "user");
            writer.key("exists");
            writer.boolean(entry.exists);
            writer.key("paths");
            write_strings(writer, entry.exclusions.paths());
            writer.key("items");
            write_strings(writer, entry.exclusions.items());
            writer.key("ignored");
            writer.begin_array();
            for (const core::IgnoredLine& line : entry.exclusions.ignored()) {
                writer.begin_object();
                writer.key("line");
                writer.unsigned_number(line.line);
                writer.key("text");
                writer.string(line.text);
                writer.key("reason");
                writer.string(line.reason);
                writer.end_object();
            }
            writer.end_array();
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    });
}

[[nodiscard]] std::string list_text(const std::vector<ExclusionsFile>& files) {
    std::string text{};
    bool any{false};
    for (const ExclusionsFile& entry : files) {
        if (!entry.exists) {
            continue;
        }
        text += fill(entry.system ? tr("{0} (system)") : tr("{0} (yours)"), {entry.file}) + "\n";
        for (const std::string& path : entry.exclusions.paths()) {
            text += fill(tr("  path  {0}"), {path}) + "\n";
            any = true;
        }
        for (const std::string& id : entry.exclusions.items()) {
            text += fill(tr("  item  {0}"), {id}) + "\n";
            any = true;
        }
        for (const core::IgnoredLine& line : entry.exclusions.ignored()) {
            text +=
                fill(tr("  ignored, line {0}: \"{1}\" ({2})"), {std::to_string(line.line), line.text, line.reason}) +
                "\n";
            any = true;
        }
    }
    if (!any) {
        text = std::string{tr("No exclusions. Add one with: housewerk exclusions add PATH|item:ID")} + "\n";
    }
    return text;
}

[[nodiscard]] takt::Status run_list(const CliContext& context, const SimpleArguments& arguments,
                                    const takt::CommandOutput& out) {
    Targets targets{};
    if (!load_targets(context, targets)) {
        return takt::Status::kSystemError;
    }
    for (ExclusionsFile& entry : targets.files) {
        if (!read_file(context, entry)) {
            return takt::Status::kSystemError;
        }
    }
    if (arguments.json) {
        const std::string json{list_json(targets.files)};
        if (json.empty()) {
            context.error(tr("error: the result could not be written as JSON"));
            return takt::Status::kSystemError;
        }
        out.line(json);
    } else {
        out.write(list_text(targets.files));
    }
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status run_add(const CliContext& context, const SimpleArguments& arguments,
                                   const takt::CommandOutput& out) {
    const std::string& line{arguments.positionals.front()};
    if (line.empty() || (line.find_first_of("\r\n") != std::string::npos) || (line.front() == '#')) {
        context.error(tr("error: exclusions add: give one path or item:ID, not a comment, a blank or several lines"));
        return takt::Status::kInvalidArgument;
    }
    Targets targets{};
    if (!load_targets(context, targets)) {
        return takt::Status::kSystemError;
    }
    ExclusionsFile& target{targets.files.front()};
    // Check the one line as the engine will read it: what it would ignore is refused here.
    const core::Exclusions parsed{core::Exclusions::parse(line, target.environment)};
    if (!parsed.ignored().empty()) {
        context.error(fill(tr("error: exclusions add: {0}"), {parsed.ignored().front().reason}));
        return takt::Status::kInvalidArgument;
    }
    if (parsed.paths().empty() && parsed.items().empty()) {
        context.error(fill(tr("error: exclusions add: \"{0}\" is neither an absolute path nor item:ID"), {line}));
        return takt::Status::kInvalidArgument;
    }
    const Expected<std::string> existing{core::read_small_file(target.file, kMaxExclusionsBytes)};
    if (!existing.has_value() && (existing.status() != takt::Status::kNotFound)) {
        context.error(fill(tr("error: {0} cannot be read"), {target.file}));
        return takt::Status::kSystemError;
    }
    const std::string current{existing.has_value() ? existing.value() : std::string{}};
    if (has_line(current, line)) {
        out.line(fill(tr("Already excluded: {0}"), {line}));
        return takt::Status::kOk;
    }
    const takt::Status written{write_store_file(target.file, append_line(current, line), target.system)};
    if (!takt::is_ok(written)) {
        context.error(fill(tr("error: {0} cannot be written"), {target.file}));
        return takt::Status::kSystemError;
    }
    out.line(fill(tr("Excluded: {0} ({1})"), {line, target.file}));
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status run_edit(const CliContext& context, const takt::CommandOutput& out) {
    Targets targets{};
    if (!load_targets(context, targets)) {
        return takt::Status::kSystemError;
    }
    ExclusionsFile& target{targets.files.front()};
    const takt::Status status{edit_store_file(context, target.file, std::string_view{}, target.system)};
    if (takt::is_ok(status) && read_file(context, target)) {
        for (const core::IgnoredLine& line : target.exclusions.ignored()) {
            context.error(fill(tr("note: line {0} is ignored: {1}"), {std::to_string(line.line), line.reason}));
        }
        out.line(fill(tr("Saved {0}"), {target.file}));
    }
    return status;
}

[[nodiscard]] takt::Status run_exclusions(const CliContext& context, const takt::CommandArguments& arguments,
                                          const takt::CommandOutput& out) {
    const takt::Span<const std::string_view> tokens{arguments.tokens()};
    if (tokens.empty()) {
        context.error(fill(tr("error: exclusions: say what to do: {0}"), {usage_text()}));
        return takt::Status::kInvalidArgument;
    }
    const std::string_view action{tokens[0U]};
    const takt::Span<const std::string_view> rest{tokens.data() + 1U, tokens.size() - 1U};
    SimpleSpec spec{};
    if (action == "list") {
        spec.json = true;
    } else if (action == "add") {
        spec.min_positionals = 1U;
        spec.max_positionals = 1U;
    } else if (action == "edit") {
        // No arguments.
    } else {
        context.error(fill(tr("error: exclusions: unknown action \"{0}\" ({1})"), {action, usage_text()}));
        return takt::Status::kInvalidArgument;
    }
    SimpleArguments parsed{};
    std::string error{};
    const takt::Status status{parse_simple_arguments(rest, spec, parsed, error)};
    if (!takt::is_ok(status)) {
        context.error(fill(tr("error: exclusions {0}: {1}"), {action, error}));
        return status;
    }
    if (action == "list") {
        return run_list(context, parsed, out);
    }
    if (action == "add") {
        return run_add(context, parsed, out);
    }
    return run_edit(context, out);
}

}  // namespace

takt::Status add_exclusions_command(CliContext& context) noexcept {
    return context.commands.add(
        "exclusions", tr("Lists, adds or edits the paths and items kept out of every clean"), usage_text(),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_exclusions(context, arguments, out);
        });
}

}  // namespace house::cli
