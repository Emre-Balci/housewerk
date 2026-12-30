/// @file engine_run.hpp
/// @brief What `scan`, `plan` and `clean` share: opening the session for their options, checking the names the user
///        gave against it, and scanning a chosen part of its items with a progress line.

#ifndef HOUSE_CLI_ENGINE_RUN_HPP
#define HOUSE_CLI_ENGINE_RUN_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "cli/cli_context.hpp"
#include "cli/selection.hpp"
#include "core/engine/scan.hpp"
#include "core/engine/session.hpp"
#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "takt/core/status.hpp"

namespace house::cli {

/// Opens the session for @p options (--user, --all-users, --custom-items); on failure writes the reason to the
/// context's errors and returns null, with @p status kInvalidArgument when the options caused it, kSystemError else.
[[nodiscard]] std::unique_ptr<core::Session> open_session_for(const CommandOptions& options, const CliContext& context,
                                                              takt::Status& status);

/// Checks @p options against the opened @p session: every --tag is some item's tag, every --item exists, --mount is
/// an absolute path on a mounted file system (its device goes to @p mount_device; 0 when --mount is not given).
/// @return kOk; kInvalidArgument with the reason written to the context's errors.
[[nodiscard]] takt::Status check_names(const CommandOptions& options, const core::Session& session,
                                       const CliContext& context, std::uint64_t& mount_device);

/// Scans the items of @p session at @p indexes. @p progress writes "Scanning n/N" to stderr as items are measured.
/// @p measurements[k] is the measurement of indexes[k]. @return false when the scan was cancelled or timed out.
[[nodiscard]] bool scan_indexes(const core::Session& session, const std::vector<std::size_t>& indexes,
                                const CliContext& context, bool progress, std::vector<core::Measurement>& measurements);

/// Writes a note to the context's errors for each problem met while loading the items (custom items left out...).
void report_issues(const core::Session& session, const CliContext& context);

/// @return the name to write in the history for this run: the account it works for.
[[nodiscard]] std::string history_user_name(const core::Session& session);

/// Carries @p plan out. As root, another account's items are cleaned by Housewerk running as that account
/// (ARCHITECTURE.md 6.3), through a per-user worker of this executable.
/// @return what core::clean returns (kOk, or why the plan could not be carried out); @p summary has what happened.
[[nodiscard]] takt::Status run_plan(const core::Session& session, const core::Plan& plan,
                                    const core::EngineContext& engine_context, core::Summary& summary);

/// Appends the summary of a clean to the history and writes a line to the log; notes on the context's errors when
/// either cannot be written.
void record_history_and_log(const core::Session& session, const core::Plan& plan, const core::Summary& summary,
                            const CliContext& context, bool scheduled = false);

}  // namespace house::cli

#endif  // HOUSE_CLI_ENGINE_RUN_HPP
