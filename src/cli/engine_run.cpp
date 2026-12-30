#include "cli/engine_run.hpp"

#include <unistd.h>

#include <atomic>
#include <functional>
#include <utility>

#include "cli/engine_setup.hpp"
#include "core/engine/cleaner.hpp"
#include "core/model/item.hpp"
#include "core/store/history.hpp"
#include "core/store/log.hpp"
#include "core/text.hpp"
#include "platform/mounts.hpp"
#include "platform/output.hpp"
#include "platform/paths.hpp"
#include "platform/spawn.hpp"
#include "server/worker.hpp"

namespace house::cli {

using core::fill;
using core::tr;

namespace {

/// Writes "Scanning n/N" to stderr, over the same line, as the lanes report items; or gives the count to the
/// context's scan_progress when a front end set one.
class ProgressObserver final : public core::ScanObserver {
public:
    ProgressObserver(const std::size_t total, const bool show,
                     const std::function<void(std::size_t, std::size_t)>* const sink) noexcept
        : total_{total}, show_{show}, sink_{sink} {}

    void measured(const std::size_t /*index*/, const core::Item& /*item*/,
                  const core::Measurement& /*measurement*/) override {
        const std::size_t done{done_.fetch_add(1U) + 1U};
        if (sink_ != nullptr) {
            (*sink_)(done, total_);
        } else if (show_) {
            static_cast<void>(platform::write_all(
                STDERR_FILENO, "\r" + fill(tr("Scanning {0}/{1} "), {std::to_string(done), std::to_string(total_)})));
        }
    }

    /// Erases the progress line.
    void clear() const {
        if (show_) {
            static_cast<void>(platform::write_all(STDERR_FILENO, "\r\x1b[2K"));
        }
    }

private:
    std::size_t total_;
    bool show_;
    const std::function<void(std::size_t, std::size_t)>* sink_;
    std::atomic<std::size_t> done_{0U};
};

}  // namespace

std::unique_ptr<core::Session> open_session_for(const CommandOptions& options, const CliContext& context,
                                                takt::Status& status) {
    core::SessionOptions session_options{};
    session_options.users = options.users;
    session_options.all_users = options.all_users;
    session_options.custom_items_file = options.custom_items;
    std::unique_ptr<core::Session> session{open_session(std::move(session_options), context)};
    const bool asked_for_users{!options.users.empty() || options.all_users || !options.custom_items.empty()};
    if (session != nullptr) {
        status = takt::Status::kOk;
    } else if (asked_for_users) {
        status = takt::Status::kInvalidArgument;
    } else {
        status = takt::Status::kSystemError;
    }
    return session;
}

takt::Status check_names(const CommandOptions& options, const core::Session& session, const CliContext& context,
                         std::uint64_t& mount_device) {
    mount_device = 0U;
    takt::Status status{takt::Status::kOk};
    const std::string tag{first_unknown_tag(session.items(), options.tags)};
    if (!tag.empty()) {
        context.error(fill(tr("error: --tag: no item has the tag \"{0}\""), {tag}));
        status = takt::Status::kInvalidArgument;
    }
    for (std::size_t index{0U}; takt::is_ok(status) && (index < options.items.size()); ++index) {
        if (session.find_item(options.items[index]) == session.items().size()) {
            context.error(fill(tr("error: --item: no item \"{0}\" (`housewerk scan --json` lists the ids; an item of a "
                                  "user ends in @user)"),
                               {options.items[index]}));
            status = takt::Status::kInvalidArgument;
        }
    }
    if (takt::is_ok(status) && !options.mount.empty()) {
        const Expected<std::string> path{platform::normalize_path(options.mount)};
        const platform::Mount* const mount{path.has_value() ? platform::mount_of(session.catalog().mounts, path.value())
                                                            : nullptr};
        if (mount == nullptr) {
            context.error(
                fill(tr("error: --mount: \"{0}\" is not an absolute path on a mounted file system"), {options.mount}));
            status = takt::Status::kInvalidArgument;
        } else {
            mount_device = mount->device;
        }
    }
    return status;
}

bool scan_indexes(const core::Session& session, const std::vector<std::size_t>& indexes, const CliContext& context,
                  const bool progress, std::vector<core::Measurement>& measurements) {
    std::vector<core::Item> subset{};
    subset.reserve(indexes.size());
    for (const std::size_t index : indexes) {
        subset.push_back(session.items()[index]);
    }
    const bool own_sink{static_cast<bool>(context.scan_progress)};
    ProgressObserver observer{subset.size(), progress && !own_sink && platform::is_terminal(STDERR_FILENO),
                              own_sink ? &context.scan_progress : nullptr};
    const core::EngineContext engine_context{session.engine_context(context.cancel)};
    core::ScanResult result{core::scan(subset, session.registries(), engine_context, core::ScanOptions{}, &observer)};
    observer.clear();
    measurements = std::move(result.measurements);
    return !result.cancelled && !result.timed_out;
}

void report_issues(const core::Session& session, const CliContext& context) {
    for (const core::LoadIssue& issue : session.issues()) {
        if (issue.item_id.empty()) {
            context.error(fill(tr("note: {0}: {1}"), {issue.source, issue.message}));
        } else {
            context.error(fill(tr("note: {0}: {1}: {2}"), {issue.source, issue.item_id, issue.message}));
        }
    }
}

std::string history_user_name(const core::Session& session) {
    const platform::Identity& identity{session.catalog().identity};
    std::string name{"root"};
    if (identity.has_target()) {
        const std::uint32_t uid{identity.target_uid()};
        name = "uid" + std::to_string(uid);
        for (const core::TargetUser& user : session.catalog().users) {
            if (user.account.uid == uid) {
                name = user.account.name;
                break;
            }
        }
    }
    return name;
}

takt::Status run_plan(const core::Session& session, const core::Plan& plan, const core::EngineContext& engine_context,
                      core::Summary& summary) {
    const Expected<std::string> self{platform::self_executable()};
    server::WorkerRunner worker{self.has_value() ? self.value() : std::string{}};
    core::CleanOptions clean_options{};
    if (self.has_value()) {
        clean_options.runner = &worker;
    }
    return core::clean(plan, session.items(), session.registries(), session.guards(), engine_context, clean_options,
                       summary);
}

void record_history_and_log(const core::Session& session, const core::Plan& plan, const core::Summary& summary,
                            const CliContext& context, const bool scheduled) {
    const core::StoreLocations& locations{session.locations()};
    core::History history{locations.history_file};
    const takt::Status appended{
        history.append(core::make_history_entry(summary, plan.id, history_user_name(session), scheduled))};
    if (!takt::is_ok(appended)) {
        context.error(fill(tr("note: the history could not be written to {0}"), {locations.history_file}));
    }
    std::size_t attention{0U};
    for (const core::ItemResult& result : summary.items) {
        if (core::outcome_needs_attention(result.outcome)) {
            ++attention;
        }
    }
    core::Log log{locations.log_dir};
    log.write(attention == 0U ? core::LogLevel::kInfo : core::LogLevel::kWarning,
              "clean plan=" + plan.id + " items=" + std::to_string(summary.items.size()) + " removed_bytes=" +
                  std::to_string(summary.removed_bytes) + " freed_bytes=" + std::to_string(summary.freed_bytes) +
                  " dry_run=" + (summary.dry_run ? "yes" : "no") + " needing_attention=" + std::to_string(attention) +
                  (summary.cancelled ? " cancelled" : ""));
    if (log.failures() != 0U) {
        context.error(fill(tr("note: the log could not be written to {0}"), {locations.log_dir}));
    }
}

}  // namespace house::cli
