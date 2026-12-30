// `housewerk find-files [PATH...] [--large] [--old] [--duplicates] [--large-mb=N] [--old-days=N] [--min-mb=N]
// [--top=N] [--hidden] [--json]` (docs/FEATURES.md, 9, item 6): large, old and duplicate files. It only reads.

#include "features/finder/finder_cli.hpp"

#include <string>
#include <vector>

#include "cli/path_argument.hpp"
#include "core/clock.hpp"
#include "core/text.hpp"
#include "features/finder/finder.hpp"
#include "features/finder/finder_format.hpp"
#include "platform/environment.hpp"
#include "platform/system_roots.hpp"
#include "platform/users.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

constexpr std::uint64_t kMaxMiB{std::uint64_t{1U} << 30U};
constexpr std::uint32_t kMaxDays{36500U};

[[nodiscard]] std::string_view usage() noexcept {
    return tr(
        "[PATH...] [--large] [--old] [--duplicates] [--large-mb=N] [--old-days=N] [--min-mb=N] [--top=N] "
        "[--hidden] [--json]");
}

/// The user folders of the account the run is for: the person who ran sudo, else this process's own account.
[[nodiscard]] std::vector<std::string> user_folders() {
    const platform::Identity identity{platform::current_identity()};
    const std::uint32_t uid{identity.has_target() ? identity.target_uid() : identity.effective_uid};
    const Expected<std::vector<platform::Account>> accounts{platform::read_accounts(platform::SystemRoots{})};
    const platform::Account* const account{accounts.has_value() ? platform::find_account(accounts.value(), uid)
                                                                : nullptr};
    if (account == nullptr) {
        return {};
    }
    // This process's variables only for its own account (as root they are root's).
    const platform::Variables variables{identity.is_root() ? platform::Variables{} : platform::process_variables()};
    const Expected<platform::UserEnvironment> first{
        platform::make_user_environment(account->name, account->home, variables, std::string_view{})};
    if (!first.has_value()) {
        return {};
    }
    const Expected<platform::UserEnvironment> second{platform::make_user_environment(
        account->name, account->home, variables, platform::read_user_dirs(first.value().config_home))};
    return finder::default_folders(second.has_value() ? second.value() : first.value());
}

/// Reads the options into @p options. @return false with the message said.
[[nodiscard]] bool parse(const CliContext& context, const takt::CommandArguments& arguments,
                         finder::FindOptions& options, bool& json, bool& defaults) {
    const bool large{arguments.has_flag("large")};
    const bool old{arguments.has_flag("old")};
    const bool duplicates{arguments.has_flag("duplicates")};
    options.hidden = arguments.has_flag("hidden");
    json = arguments.has_flag("json");
    const takt::Result<std::uint64_t> large_mb{
        arguments.unsigned_option<std::uint64_t>("large-mb", finder::kDefaultLargeMiB)};
    const takt::Result<std::uint32_t> old_days{
        arguments.unsigned_option<std::uint32_t>("old-days", finder::kDefaultOldDays)};
    const takt::Result<std::uint64_t> min_mb{
        arguments.unsigned_option<std::uint64_t>("min-mb", finder::kDefaultMinMiB)};
    const takt::Result<std::size_t> top{arguments.unsigned_option<std::size_t>("top", finder::kDefaultTop)};
    const std::size_t known{
        (large ? 1U : 0U) + (old ? 1U : 0U) + (duplicates ? 1U : 0U) + (options.hidden ? 1U : 0U) + (json ? 1U : 0U) +
        (arguments.option("large-mb").has_value() ? 1U : 0U) + (arguments.option("old-days").has_value() ? 1U : 0U) +
        (arguments.option("min-mb").has_value() ? 1U : 0U) + (arguments.option("top").has_value() ? 1U : 0U)};
    const std::size_t positionals{arguments.positional_count()};
    const bool values_ok{large_mb.has_value() && (large_mb.value() > 0U) && (large_mb.value() <= kMaxMiB) &&
                         old_days.has_value() && (old_days.value() > 0U) && (old_days.value() <= kMaxDays) &&
                         min_mb.has_value() && (min_mb.value() > 0U) && (min_mb.value() <= kMaxMiB) &&
                         top.has_value() && (top.value() > 0U) && (top.value() <= finder::kMaxTop)};
    if (!values_ok || (known + positionals != arguments.tokens().size())) {
        context.error(fill(tr("error: find-files takes {0}"), {usage()}));
        return false;
    }
    // None of the three lists named: all of them.
    const bool all{!large && !old && !duplicates};
    options.large = all || large;
    options.old = all || old;
    options.duplicates = all || duplicates;
    options.large_bytes = large_mb.value() * finder::kMiB;
    options.old_days = old_days.value();
    options.min_bytes = min_mb.value() * finder::kMiB;
    options.top = top.value();
    for (std::size_t index{0U}; index < positionals; ++index) {
        const std::string given{arguments.positional(index).value_or("")};
        const std::string path{absolute_path_argument(given)};
        if (path.empty()) {
            context.error(fill(tr("error: find-files: \"{0}\" is not a usable path"), {given}));
            return false;
        }
        options.folders.push_back(path);
    }
    defaults = options.folders.empty();
    if (defaults) {
        options.folders = user_folders();
    }
    if (options.folders.empty()) {
        context.error(std::string{tr("error: find-files: this account has no user folders to search; name a folder")});
        return false;
    }
    return true;
}

[[nodiscard]] takt::Status run_find_files(CliContext& context, const takt::CommandArguments& arguments,
                                          const takt::CommandOutput& out) {
    finder::FindOptions options{};
    bool json{false};
    bool defaults{false};
    if (!parse(context, arguments, options, json, defaults)) {
        return takt::Status::kInvalidArgument;
    }
    options.now = core::wall_now();
    options.cancel = context.cancel;
    if (context.terminal.output && !json) {
        context.error(std::string{tr("Searching... (duplicates are compared byte by byte, which takes a while)")});
    }
    finder::FindResult result{finder::find_files(options)};
    if (defaults && result.folders.empty() && !result.cancelled) {
        std::string looked{};
        for (const std::string& folder : options.folders) {
            looked += looked.empty() ? folder : ", " + folder;
        }
        context.error(
            fill(std::string{tr("find-files: none of your user folders exists ({0}); name a folder")}, {looked}));
    }
    if (defaults) {
        result.missing.clear();  // a user folder this account does not have is not a mistake
    }
    out.line(json ? finder::render_json(result, options) : finder::render_text(result, options));
    if (result.cancelled) {
        context.set_outcome(ExitCode::kCancelled);
    } else if (result.folders.empty()) {
        context.set_outcome(ExitCode::kPartial);
    } else {
        // A report: found or not, it went well.
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status register_finder_commands(CliContext& context) noexcept {
    return context.commands.add(
        "find-files", tr("Finds large, old and duplicate files in your folders (changes nothing)"), usage(),
        [&context](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
            return run_find_files(context, arguments, out);
        });
}

}  // namespace house::cli
