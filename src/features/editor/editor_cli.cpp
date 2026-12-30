// `housewerk edit FILE [--read-only]` (docs/FEATURES.md, 9, item 13): Housewerk's own editor at this terminal. The
// model is editor.hpp; here are the raw terminal, the loop that feeds it keys and draws it, and the file work it asks
// for.

#include "features/editor/editor_cli.hpp"

#include <unistd.h>

#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "core/text.hpp"
#include "features/editor/editor.hpp"
#include "platform/expected.hpp"
#include "platform/output.hpp"
#include "platform/paths.hpp"
#include "platform/raw_terminal.hpp"
#include "platform/text_file.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

/// How long a read waits for keys before the screen is drawn again (and a lone ESC counts as the Escape key).
constexpr std::chrono::milliseconds kInputWait{150};
constexpr std::size_t kMaxInputBytes{4096U};
/// The rounds of one editing session: its loop's bound (years of keys at one round each 150 ms).
constexpr std::uint64_t kMaxRounds{1000000000U};
constexpr std::uint32_t kDefaultRows{24U};
constexpr std::uint32_t kDefaultColumns{80U};
constexpr std::uint32_t kChromeRows{3U};
constexpr std::size_t kMaxCurrentFolder{4096U};

/// @p text as an absolute, normalized path (a relative one taken from the current folder), links left as they are:
/// the editor refuses a link rather than following it. Empty when it cannot be made one.
[[nodiscard]] std::string absolute_path(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    std::string candidate{text};
    if (text.front() != '/') {
        std::string folder(kMaxCurrentFolder, '\0');
        if (::getcwd(folder.data(), folder.size()) == nullptr) {
            return {};
        }
        folder.resize(folder.find('\0'));
        candidate = platform::join_path(folder, text);
    }
    const Expected<std::string> normalized{platform::normalize_path(candidate)};
    return normalized.has_value() ? normalized.value() : std::string{};
}

[[nodiscard]] std::string opening_problem(const takt::Status status) {
    if (status == takt::Status::kNotFound) {
        return std::string{tr("its folder does not exist")};
    }
    if (status == takt::Status::kPermissionDenied) {
        return std::string{tr("it is a link or not a plain file, or this account may not read it")};
    }
    if (status == takt::Status::kResourceLimit) {
        return std::string{tr("it is larger than 16 MiB")};
    }
    if (status == takt::Status::kInvalidArgument) {
        return std::string{tr("it is not a path of a file")};
    }
    return std::string{takt::to_string(status)};
}

[[nodiscard]] editor::EditorOptions options_for(const platform::TextFile& file, const bool read_only) {
    editor::EditorOptions options{};
    options.new_file = !file.identity.exists;
    if (read_only) {
        options.read_only = true;
        options.read_only_reason = std::string{tr("opened for reading only")};
    } else if (file.content.find('\0') != std::string::npos) {
        options.read_only = true;
        options.read_only_reason = std::string{tr("a binary file (it holds NUL bytes)")};
    } else if (!file.identity.writable) {
        options.read_only = true;
        options.read_only_reason = file.identity.exists ? std::string{tr("this account may not write it")}
                                                        : std::string{tr("this account may not write in its folder")};
    } else {
        // Editable.
    }
    // As root, a file root owns (or a new one root would own) is the system's: the first save asks once more.
    options.confirm_root_save = (::geteuid() == 0U) && (!file.identity.exists || (file.identity.uid == 0U));
    return options;
}

/// The text of an editor that must end without the person (SIGTERM, SIGHUP, the terminal gone): written to
/// "<path>.save", never over an existing file. @return the sentence that says where it went, or that it was lost.
[[nodiscard]] std::string rescue(const editor::Editor& editor) {
    const std::string saved{editor.path() + ".save"};
    const takt::Status status{platform::save_text_file(saved, editor.content(), platform::FileIdentity{}, false)};
    return takt::is_ok(status) ? fill(tr("The editor was stopped; the unsaved text is in {0}."), {saved})
                               : fill(tr("The editor was stopped; the unsaved text could not be kept ({0})."),
                                      {std::string{takt::to_string(status)}});
}

/// Carries out a save the editor asked for and tells it how it went; the file's identity follows the saved file.
void save(editor::Editor& editor, const editor::Request request, platform::FileIdentity& identity) {
    const takt::Status status{platform::save_text_file(editor.path(), editor.content(), identity,
                                                       request == editor::Request::kSaveOverwrite)};
    if (takt::is_ok(status)) {
        const Expected<platform::FileIdentity> now{platform::text_file_identity(editor.path())};
        if (now.has_value()) {
            identity = now.value();
        }
    }
    editor.save_done(status);
}

/// Feeds the editor keys and draws it until the person quits or the run must end. @return how it ended.
[[nodiscard]] std::string edit_loop(editor::Editor& editor, platform::FileIdentity& identity,
                                    const CliContext& context) {
    std::string pending{};
    for (std::uint64_t round{0U}; (round < kMaxRounds) && !editor.done(); ++round) {
        if (context.cancelled()) {
            return editor.modified() ? rescue(editor) : std::string{tr("The editor was stopped.")};
        }
        std::uint32_t rows{kDefaultRows};
        std::uint32_t columns{kDefaultColumns};
        static_cast<void>(platform::terminal_size(STDOUT_FILENO, rows, columns));
        static_cast<void>(platform::write_all(STDOUT_FILENO, editor.render(rows, columns)));
        const takt::Status read{platform::read_input(STDIN_FILENO, kInputWait, kMaxInputBytes, pending)};
        if ((read == takt::Status::kDisconnected) || (read == takt::Status::kSystemError)) {
            return editor.modified() ? rescue(editor) : std::string{tr("The terminal went away.")};
        }
        const std::uint32_t page{(rows > kChromeRows) ? (rows - kChromeRows) : 1U};
        for (const editor::Key& key : editor::decode_keys(pending, read == takt::Status::kTimeout)) {
            const editor::Request request{editor.handle(key, page)};
            if ((request == editor::Request::kSave) || (request == editor::Request::kSaveOverwrite)) {
                save(editor, request, identity);
            }
            if (editor.done()) {
                break;
            }
        }
    }
    return editor.modified() ? fill(tr("Closed {0} without saving the changes."), {editor.path()})
                             : fill(tr("Closed {0}."), {editor.path()});
}

[[nodiscard]] takt::Status run_edit(CliContext& context, const takt::CommandArguments& arguments,
                                    const takt::CommandOutput& out) {
    const bool read_only{arguments.has_flag("read-only")};
    const auto given{arguments.positional(0U)};
    const std::size_t known{(read_only ? 1U : 0U) + 1U};
    if (!given.has_value() || (arguments.positional_count() != 1U) || (known != arguments.tokens().size())) {
        context.error(std::string{tr("error: edit takes FILE [--read-only]")});
        return takt::Status::kInvalidArgument;
    }
    const std::string path{absolute_path(std::string{given.value()})};
    if (path.empty()) {
        context.error(fill(tr("error: edit: {0} is not a path of a file"), {std::string{given.value()}}));
        return takt::Status::kInvalidArgument;
    }
    std::string outcome{};
    const takt::Status status{run_editor(path, read_only, context, outcome)};
    if (takt::is_ok(status)) {
        out.line(outcome);
    } else {
        context.error(fill(tr("error: edit: {0}"), {outcome}));
    }
    return status;
}

}  // namespace

takt::Status run_editor(const std::string& path, const bool read_only, const CliContext& context,
                        std::string& outcome) {
    if (!context.terminal.input || !context.terminal.output) {
        outcome = std::string{tr("the editor needs a terminal on stdin and stdout")};
        return takt::Status::kInvalidArgument;
    }
    Expected<platform::TextFile> read{platform::read_text_file(path, editor::kMaxFileBytes)};
    if (!read.has_value()) {
        outcome = fill(tr("{0} cannot be opened: {1}"), {path, opening_problem(read.status())});
        return read.status();
    }
    platform::TextFile file{read.take()};
    platform::FileIdentity identity{file.identity};
    editor::Editor editor{path, file.content, options_for(file, read_only)};
    file.content.clear();
    platform::RawTerminal terminal{};
    const takt::Status entered{terminal.enter(STDIN_FILENO, STDOUT_FILENO)};
    if (!takt::is_ok(entered)) {
        outcome = std::string{tr("the terminal could not be set up for the editor")};
        return takt::Status::kInvalidArgument;
    }
    outcome = edit_loop(editor, identity, context);
    terminal.restore();
    return takt::Status::kOk;
}

takt::Status register_editor_commands(CliContext& context) noexcept {
    return context.commands.add(
        "edit", tr("Edits a text file in Housewerk's own editor (^S saves, ^Q quits); --read-only only shows it"),
        tr("FILE [--read-only]"),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_edit(context, arguments, out);
        });
}

}  // namespace house::cli
