#include "core/engine/snapshot.hpp"

#include <chrono>
#include <utility>

#include "core/text.hpp"
#include "platform/environment.hpp"
#include "platform/expected.hpp"

namespace house::core {

namespace {

constexpr std::chrono::minutes kSnapshotTime{30};
constexpr std::chrono::seconds kQuestionTime{30};
constexpr std::size_t kMaxMessage{400U};

[[nodiscard]] platform::SpawnResult run(const std::vector<std::string>& arguments,
                                        const std::chrono::milliseconds timeout, const bool interruptible) {
    platform::SpawnOptions spawn{};
    spawn.arguments = arguments;
    spawn.environment = platform::sanitized_environment(platform::process_variables(), std::vector<std::string>{});
    spawn.timeout = timeout;
    spawn.interruptible = interruptible;
    platform::SpawnResult result{};
    if (!takt::is_ok(platform::run_program(spawn, result))) {
        result.exit_code = -1;
    }
    return result;
}

}  // namespace

SnapshotSetup find_snapshot_tool(const std::string& search_path) {
    SnapshotSetup setup{};
    Expected<std::string> snapper{platform::find_program("snapper", search_path)};
    if (snapper.has_value()) {
        const platform::SpawnResult configs{run({snapper.value(), "list-configs"}, kQuestionTime, true)};
        // A "root" configuration is what snapshots the system; snapper alone may only manage /home.
        if (configs.succeeded() && (configs.output.find("root") != std::string::npos)) {
            setup.tool = SnapshotTool::kSnapper;
            setup.program = snapper.take();
        }
    }
    if (setup.tool == SnapshotTool::kNone) {
        Expected<std::string> timeshift{platform::find_program("timeshift", search_path)};
        if (timeshift.has_value()) {
            setup.tool = SnapshotTool::kTimeshift;
            setup.program = timeshift.take();
        }
    }
    return setup;
}

std::vector<std::string> snapshot_command(const SnapshotSetup& setup, const std::string_view description) {
    std::vector<std::string> command{};
    if (setup.tool == SnapshotTool::kSnapper) {
        command = {setup.program,         "--config", "root", "create", "--description", std::string{description},
                   "--cleanup-algorithm", "number"};
    } else if (setup.tool == SnapshotTool::kTimeshift) {
        command = {setup.program, "--create", "--comments", std::string{description}, "--scripted"};
    } else {
        // No tool: no command.
    }
    return command;
}

std::string_view snapshot_tool_name(const SnapshotTool tool) noexcept {
    std::string_view name{};
    if (tool == SnapshotTool::kSnapper) {
        name = "snapper";
    } else if (tool == SnapshotTool::kTimeshift) {
        name = "timeshift";
    } else {
        // none: empty
    }
    return name;
}

std::vector<std::string> system_item_ids(const std::vector<Item>& items) {
    std::vector<std::string> ids{};
    for (const Item& item : items) {
        if (item.scope == Scope::kSystem) {
            ids.push_back(item.id);
        }
    }
    return ids;
}

bool plan_touches_system(const Plan& plan, const std::vector<std::string>& system_item_ids) {
    bool touches{false};
    for (const ItemPlan& item : plan.items) {
        if (!item.has_work()) {
            continue;
        }
        for (const std::string& id : system_item_ids) {
            if (id == item.item_id) {
                touches = true;
                break;
            }
        }
        if (touches) {
            break;
        }
    }
    return touches;
}

takt::Status take_snapshot(const SnapshotSetup& setup, const std::string_view description, std::string& message) {
    const std::vector<std::string> command{snapshot_command(setup, description)};
    if (command.empty()) {
        message = std::string{tr("no snapshot tool is set up (snapper with a root configuration, or Timeshift)")};
        return takt::Status::kNotFound;
    }
    const platform::SpawnResult result{run(command, kSnapshotTime, false)};
    takt::Status status{takt::Status::kOk};
    if (!result.succeeded()) {
        message = result.errors.substr(0U, kMaxMessage);
        if (message.empty()) {
            message = std::string{tr("the snapshot tool did not succeed")};
        }
        status = takt::Status::kSystemError;
    }
    return status;
}

}  // namespace house::core
