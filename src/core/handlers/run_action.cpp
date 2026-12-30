#include "core/handlers/run_action.hpp"

#include <cstdint>
#include <utility>

#include "platform/spawn.hpp"

namespace house::core {

namespace {

constexpr std::uint32_t kMaxTimeoutSeconds{86400U};

[[nodiscard]] bool parse_seconds(const std::string& text, std::uint32_t& seconds) noexcept {
    std::uint64_t value{0U};
    bool valid{!text.empty() && (text.size() <= 6U)};
    for (const char digit : text) {
        if ((digit < '0') || (digit > '9')) {
            valid = false;
            break;
        }
        value = (value * 10U) + static_cast<std::uint64_t>(digit - '0');
    }
    valid = valid && (value >= 1U) && (value <= kMaxTimeoutSeconds);
    if (valid) {
        seconds = static_cast<std::uint32_t>(value);
    }
    return valid;
}

}  // namespace

bool read_command_options(const Parameters& parameters, PlannedCommand& command) {
    bool valid{true};
    if (parameters.has("timeout")) {
        const std::string* const timeout{parameters.text("timeout")};
        valid = (timeout != nullptr) && parse_seconds(*timeout, command.timeout_seconds);
    }
    if (valid && parameters.has("interruptible")) {
        const std::string* const interruptible{parameters.text("interruptible")};
        valid = (interruptible != nullptr) && ((*interruptible == "true") || (*interruptible == "false"));
        command.interruptible = valid && (*interruptible == "true");
    }
    if (valid && parameters.has("description")) {
        const std::string* const description{parameters.text("description")};
        valid = description != nullptr;
        if (valid) {
            command.description = *description;
        }
    }
    return valid;
}

takt::Status RunAction::validate(const Item& item) const {
    const std::vector<std::string>* const command{item.action.parameters.list("command")};
    PlannedCommand options{};
    bool valid{(command != nullptr) && !command->empty() && !command->front().empty() &&
               read_command_options(item.action.parameters, options)};
    for (const auto& parameter : item.action.parameters.all()) {
        const std::string& key{parameter.first};
        valid =
            valid && ((key == "command") || (key == "timeout") || (key == "interruptible") || (key == "description"));
    }
    return valid ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

Expected<ItemPlan> RunAction::plan(const Item& item, const EngineContext& context) const {
    static_cast<void>(context);  // unused here
    const std::vector<std::string>* const arguments{item.action.parameters.list("command")};
    if ((arguments == nullptr) || arguments->empty()) {
        return Expected<ItemPlan>::failure(takt::Status::kInvalidArgument);
    }
    Expected<std::string> program{platform::find_program(arguments->front())};
    if (!program.has_value()) {
        return Expected<ItemPlan>::failure(program.status());
    }
    PlannedCommand command{};
    if (!read_command_options(item.action.parameters, command)) {
        return Expected<ItemPlan>::failure(takt::Status::kInvalidArgument);
    }
    command.arguments = *arguments;
    command.arguments.front() = program.take();
    if (command.description.empty()) {
        command.description = item.name;
    }
    ItemPlan plan{};
    plan.item_id = item.id;
    plan.commands.push_back(std::move(command));
    return Expected<ItemPlan>::success(std::move(plan));
}

}  // namespace house::core
