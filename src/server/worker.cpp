#include "server/worker.hpp"

#include <chrono>
#include <cstdint>
#include <utility>
#include <vector>

#include "platform/expected.hpp"
#include "platform/spawn.hpp"
#include "platform/users.hpp"
#include "server/codec.hpp"

namespace house::server {

namespace {

/// The worker's own time limit, beyond the commands' timeouts: deleting a large tree takes a while.
constexpr std::chrono::hours kDeleteTime{2};

[[nodiscard]] core::ItemResult failed(std::string item_id, std::string message) {
    core::ItemResult result{};
    result.item_id = std::move(item_id);
    result.outcome = core::Outcome::kFailed;
    result.errors = 1U;
    result.message = std::move(message);
    return result;
}

}  // namespace

core::ItemResult WorkerRunner::run(const core::Item& item, const core::ItemPlan& plan,
                                   const core::EngineContext& context) {
    if (!item.has_owner || (item.owner.uid == 0U)) {
        return failed(item.id, "only another account's items go to the worker");
    }
    Expected<platform::Credentials> credentials{
        platform::credentials_of(item.owner.user, item.owner.uid, item.owner.gid)};
    if (!credentials.has_value()) {
        return failed(item.id, "the groups of " + item.owner.user + " cannot be read");
    }
    const platform::Credentials owner{credentials.take()};
    WorkerRequest request{};
    request.plan = plan;
    request.now_unix = context.now_unix;

    platform::SpawnOptions spawn{};
    spawn.arguments = {program_, "worker", "--stdio"};
    platform::Variables from{};
    from["HOME"] = item.owner.home;
    from["USER"] = item.owner.user;
    spawn.environment = platform::sanitized_environment(from, std::vector<std::string>{"HOME", "USER"});
    spawn.input = encode_worker_request(request);
    std::chrono::seconds commands{0};
    for (const core::PlannedCommand& command : plan.commands) {
        commands += std::chrono::seconds{command.timeout_seconds};
    }
    spawn.timeout = std::chrono::duration_cast<std::chrono::milliseconds>(kDeleteTime + commands);
    spawn.cancel = context.cancel;
    spawn.run_as = &owner;
    platform::SpawnResult outcome{};
    const takt::Status status{platform::run_program(spawn, outcome)};
    if (!takt::is_ok(status)) {
        return failed(item.id, (status == takt::Status::kPermissionDenied)
                                   ? std::string{"the worker could not take the account of "} + item.owner.user
                                   : std::string{"the worker could not be started"});
    }
    core::ItemResult result{};
    if (!takt::is_ok(decode_item_result(outcome.output, result))) {
        std::string message{"the worker gave no result"};
        if (outcome.timed_out) {
            message = "the worker took too long and was stopped";
        } else if (outcome.cancelled) {
            message = "cancelled";
        } else {
            // No result for another reason.
        }
        return failed(item.id, std::move(message));
    }
    result.item_id = item.id;
    return result;
}

std::string serve_worker_request(const std::string_view request, const core::SessionOptions& options,
                                 const std::atomic<bool>* const cancel) {
    WorkerRequest decoded{};
    if (!takt::is_ok(decode_worker_request(request, decoded))) {
        return encode_item_result(failed({}, "the worker's request is not valid"));
    }
    if (platform::current_identity().is_root()) {
        // The worker exists to drop root: one that still has it does nothing.
        return encode_item_result(failed(decoded.plan.item_id, "the worker refuses to run as root"));
    }
    core::SessionOptions own{options};
    own.users.clear();
    own.all_users = false;
    own.use_process_variables = false;
    core::SessionError error{};
    const std::unique_ptr<core::Session> session{core::Session::open(core::Registries{}, own, error)};
    if (session == nullptr) {
        return encode_item_result(failed(decoded.plan.item_id, "the worker cannot check paths: " + error.message));
    }
    core::EngineContext context{session->engine_context(cancel)};
    context.now_unix = decoded.now_unix;
    core::ItemResult result{core::carry_out(decoded.plan, nullptr, session->guards(), context)};
    result.item_id = decoded.plan.item_id;
    return encode_item_result(result);
}

}  // namespace house::server
