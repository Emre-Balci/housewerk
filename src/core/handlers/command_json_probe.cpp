#include "core/handlers/command_json_probe.hpp"

#include <chrono>
#include <utility>

#include "core/handlers/run_action.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"
#include "platform/expected.hpp"
#include "platform/spawn.hpp"
#include "takt/json/json_reader.hpp"

namespace house::core {

namespace {

/// The most levels of a dotted key.
constexpr std::size_t kMaxKeyLevels{16U};

[[nodiscard]] std::vector<std::string_view> split_key(std::string_view key) {
    std::vector<std::string_view> parts{};
    // Each pass consumes one part and its dot.
    while (!key.empty() && (parts.size() <= kMaxKeyLevels)) {
        const std::size_t dot{key.find('.')};
        parts.push_back(key.substr(0U, dot));
        key.remove_prefix((dot == std::string_view::npos) ? key.size() : (dot + 1U));
    }
    return parts;
}

[[nodiscard]] bool valid_key(const std::string& key) {
    const std::vector<std::string_view> parts{split_key(key)};
    bool valid{!parts.empty() && (parts.size() <= kMaxKeyLevels)};
    for (const std::string_view part : parts) {
        valid = valid && !part.empty();
    }
    return valid;
}

}  // namespace

takt::Status read_json_number_at(const std::string_view json, const std::string_view key, std::uint64_t& value) {
    const std::vector<std::string_view> parts{split_key(key)};
    if (parts.empty() || (parts.size() > kMaxKeyLevels)) {
        return takt::Status::kInvalidArgument;
    }
    takt::JsonReader reader{json_span(json)};
    // Each level: look through the object for the part's member. A member found before the last level stops the
    // visit with kAlreadyExists, leaving the reader at its value, the object of the next level.
    constexpr takt::Status kFound{takt::Status::kAlreadyExists};
    takt::Status status{takt::Status::kOk};
    for (std::size_t level{0U}; level < parts.size(); ++level) {
        const bool last{(level + 1U) == parts.size()};
        bool found{false};
        status = takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
            takt::Status member{takt::Status::kOk};
            if (!found && json_name_is(name, parts[level])) {
                found = true;
                member = last ? takt::read_unsigned(reader, value) : kFound;
            } else {
                member = reader.skip_value();
            }
            return member;
        });
        if (!found && takt::is_ok(status)) {
            status = takt::Status::kNotFound;
        }
        if (status == kFound) {
            status = takt::Status::kOk;
        } else if (!last && takt::is_ok(status)) {
            // Unreachable: a found member of a middle level ends the visit with kFound.
            status = takt::Status::kInvalidArgument;
        } else {
            // The last level's result, or an error.
        }
        if (!takt::is_ok(status)) {
            break;
        }
    }
    return status;
}

takt::Status CommandJsonProbe::validate(const Item& item) const {
    const std::vector<std::string>* const command{item.probe.parameters.list("command")};
    const std::vector<std::string>* const keys{item.probe.parameters.list("keys")};
    PlannedCommand options{};
    bool valid{(command != nullptr) && !command->empty() && !command->front().empty() && (keys != nullptr) &&
               !keys->empty() && read_command_options(item.probe.parameters, options)};
    if (valid) {
        for (const std::string& key : *keys) {
            valid = valid && valid_key(key);
        }
    }
    return valid ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

Measurement CommandJsonProbe::measure(const Item& item, const EngineContext& context) const {
    Measurement measurement{};
    const std::vector<std::string>* const arguments{item.probe.parameters.list("command")};
    const std::vector<std::string>* const keys{item.probe.parameters.list("keys")};
    PlannedCommand options{};
    if ((arguments == nullptr) || arguments->empty() || (keys == nullptr) ||
        !read_command_options(item.probe.parameters, options)) {
        measurement.state = MeasureState::kFailed;
        measurement.status = takt::Status::kInvalidArgument;
        return measurement;
    }
    Expected<std::string> program{platform::find_program(arguments->front())};
    if (!program.has_value()) {
        measurement.state = MeasureState::kAbsent;
        measurement.note = fill(tr("{0} is not installed"), {arguments->front()});
        return measurement;
    }
    platform::SpawnOptions spawn{};
    spawn.arguments = *arguments;
    spawn.arguments.front() = program.take();
    platform::Variables from{};
    if (item.has_owner) {
        from["HOME"] = item.owner.home;
    }
    spawn.environment = platform::sanitized_environment(from, std::vector<std::string>{"HOME"});
    spawn.timeout = std::chrono::seconds{options.timeout_seconds};
    spawn.cancel = context.cancel;
    platform::SpawnResult result{};
    const takt::Status status{platform::run_program(spawn, result)};
    if (result.cancelled) {
        measurement.state = MeasureState::kCancelled;
        return measurement;
    }
    if (!takt::is_ok(status) || !result.succeeded()) {
        measurement.state = MeasureState::kFailed;
        measurement.status = takt::is_ok(status) ? takt::Status::kSystemError : status;
        measurement.note =
            fill(result.timed_out ? tr("{0} took too long") : tr("{0} did not succeed"), {arguments->front()});
        return measurement;
    }
    bool partial{false};
    for (const std::string& key : *keys) {
        std::uint64_t value{0U};
        if (takt::is_ok(read_json_number_at(result.output, key, value))) {
            measurement.bytes += value;
        } else {
            partial = true;
        }
    }
    measurement.state = partial ? MeasureState::kPartial : MeasureState::kMeasured;
    if (partial) {
        measurement.note = std::string{tr("the program's report lacks some sizes")};
    }
    return measurement;
}

}  // namespace house::core
