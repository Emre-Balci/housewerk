/// @file worker.hpp
/// @brief The per-user worker (docs/ARCHITECTURE.md, 6.3): as root, a user's files are cleaned by Housewerk running as that
///        user, never with root's credentials.
///
/// Root's engine (WorkerRunner) executes `housewerk worker --stdio` again with SpawnOptions::run_as, so the child
/// takes the owner's groups, gid and uid before exec, proves root cannot be regained and sets no-new-privileges. The
/// item's plan goes in on stdin as one JSON line; the worker opens its own guards as that account (its homes, its
/// exclusions, the system policy), checks every root again, lets the walker check every root's identity, and
/// answers with the item's result on stdout. A worker started as root refuses.

#ifndef HOUSE_SERVER_WORKER_HPP
#define HOUSE_SERVER_WORKER_HPP

#include <atomic>
#include <string>
#include <string_view>

#include "core/engine/cleaner.hpp"
#include "core/engine/session.hpp"

namespace house::server {

/// The root side: cleans an item of another account through the worker.
class WorkerRunner final : public core::UserRunner {
public:
    /// @p program: Housewerk's own executable (platform::self_executable()).
    explicit WorkerRunner(std::string program) : program_{std::move(program)} {}

    [[nodiscard]] core::ItemResult run(const core::Item& item, const core::ItemPlan& plan,
                                       const core::EngineContext& context) override;

private:
    std::string program_;
};

/// The worker side: cleans the item of @p request (encode_worker_request's JSON) as this process's account and
/// @return the result as JSON (encode_item_result). @p options locate the system (its roots); the users are this
/// process's own account. Refuses (a failed result) when this process is root or the request is not valid.
[[nodiscard]] std::string serve_worker_request(std::string_view request, const core::SessionOptions& options,
                                               const std::atomic<bool>* cancel);

}  // namespace house::server

#endif  // HOUSE_SERVER_WORKER_HPP
