#include "catalog/containers.hpp"

#include <array>
#include <chrono>
#include <memory>
#include <utility>

#include "catalog/system_packages.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"
#include "platform/expected.hpp"
#include "platform/spawn.hpp"
#include "platform/users.hpp"
#include "takt/json/json_reader.hpp"

namespace house::catalog {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kMaxKinds{8U};
constexpr std::chrono::seconds kTimeout{120};

struct Unit final {
    std::string_view name;
    std::uint64_t factor;
};

constexpr std::uint64_t kThousand{1000U};
constexpr std::array<Unit, 6U> kUnits{{{"B", 1U},
                                       {"kB", kThousand},
                                       {"MB", kThousand* kThousand},
                                       {"GB", kThousand * kThousand * kThousand},
                                       {"TB", kThousand * kThousand * kThousand* kThousand},
                                       {"PB", kThousand * kThousand * kThousand * kThousand * kThousand}}};

[[nodiscard]] bool is_digit(const char character) noexcept {
    return (character >= '0') && (character <= '9');
}

}  // namespace

takt::Status parse_engine_size(std::string_view text, std::uint64_t& bytes) {
    std::uint64_t whole{0U};
    std::uint64_t fraction{0U};
    std::uint64_t scale{1U};
    std::size_t index{0U};
    constexpr std::size_t kMaxDigits{15U};
    while ((index < text.size()) && is_digit(text[index]) && (index < kMaxDigits)) {
        whole = (whole * 10U) + static_cast<std::uint64_t>(text[index] - '0');
        ++index;
    }
    if (index == 0U) {
        return takt::Status::kInvalidArgument;
    }
    if ((index < text.size()) && (text[index] == '.')) {
        ++index;
        // Up to 6 decimals count; more digits are read and dropped.
        for (std::size_t digits{0U}; (index < text.size()) && is_digit(text[index]) && (digits < kMaxDigits);
             ++digits) {
            if (scale < 1000000U) {
                fraction = (fraction * 10U) + static_cast<std::uint64_t>(text[index] - '0');
                scale *= 10U;
            }
            ++index;
        }
    }
    while ((index < text.size()) && (text[index] == ' ')) {
        ++index;
    }
    const std::string_view rest{text.substr(index)};
    takt::Status status{takt::Status::kInvalidArgument};
    // The longest unit name that the rest starts with ("kB" before "B").
    for (std::size_t unit{kUnits.size()}; unit > 0U; --unit) {
        const Unit& candidate{kUnits[unit - 1U]};
        if (rest.substr(0U, candidate.name.size()) == candidate.name) {
            bytes = (whole * candidate.factor) + ((fraction * candidate.factor) / scale);
            status = takt::Status::kOk;
            break;
        }
    }
    return status;
}

takt::Status reclaimable_bytes(std::string_view output, const std::vector<std::string>& kinds, std::uint64_t& bytes) {
    std::uint64_t total{0U};
    bool any{false};
    // Each pass takes one line.
    while (!output.empty()) {
        const std::size_t end{output.find('\n')};
        const std::string_view line{output.substr(0U, end)};
        output.remove_prefix((end == std::string_view::npos) ? output.size() : (end + 1U));
        std::string type{};
        std::string reclaimable{};
        takt::JsonReader reader{core::json_span(line)};
        const takt::Status parsed{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
            takt::Status member{takt::Status::kOk};
            if (core::json_name_is(name, "Type")) {
                member = core::read_json_string(reader, type);
            } else if (core::json_name_is(name, "Reclaimable")) {
                member = core::read_json_string(reader, reclaimable);
            } else {
                member = reader.skip_value();
            }
            return member;
        })};
        std::uint64_t size{0U};
        if (takt::is_ok(parsed) && takt::is_ok(parse_engine_size(reclaimable, size))) {
            any = true;
            for (const std::string& kind : kinds) {
                if (kind == type) {
                    total += size;
                }
            }
        }
    }
    if (any) {
        bytes = total;
    }
    return any ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

takt::Status ContainerDfProbe::validate(const core::Item& item) const {
    const std::string* const engine{item.probe.parameters.text("engine")};
    const std::vector<std::string>* const kinds{item.probe.parameters.list("kinds")};
    const bool valid{(engine != nullptr) && !engine->empty() && (kinds != nullptr) && !kinds->empty() &&
                     (kinds->size() <= kMaxKinds) && (item.probe.parameters.all().size() == 2U)};
    return valid ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

core::Measurement ContainerDfProbe::measure(const core::Item& item, const core::EngineContext& context) const {
    core::Measurement measurement{};
    const std::string* const engine{item.probe.parameters.text("engine")};
    const std::vector<std::string>* const kinds{item.probe.parameters.list("kinds")};
    if ((engine == nullptr) || (kinds == nullptr)) {
        measurement.state = core::MeasureState::kFailed;
        return measurement;
    }
    const platform::Identity identity{(context.catalog != nullptr) ? context.catalog->identity
                                                                   : platform::current_identity()};
    if (item.has_owner && (item.owner.uid != identity.effective_uid)) {
        measurement.state = core::MeasureState::kUnavailable;
        measurement.note =
            fill(tr("measured only by {0} (the engine reports the account it runs as)"), {item.owner.user});
        return measurement;
    }
    Expected<std::string> program{platform::find_program(*engine)};
    if (!program.has_value()) {
        measurement.state = core::MeasureState::kAbsent;
        return measurement;
    }
    platform::SpawnOptions spawn{};
    spawn.arguments = {program.take(), "system", "df", "--format", "{{json .}}"};
    spawn.environment = platform::sanitized_environment(platform::process_variables(),
                                                        std::vector<std::string>{"HOME", "USER", "XDG_RUNTIME_DIR"});
    spawn.timeout = kTimeout;
    spawn.cancel = context.cancel;
    platform::SpawnResult result{};
    const takt::Status status{platform::run_program(spawn, result)};
    if (result.cancelled) {
        measurement.state = core::MeasureState::kCancelled;
    } else if (!takt::is_ok(status) || !result.succeeded()) {
        measurement.state = core::MeasureState::kUnavailable;
        measurement.note = fill(tr("{0} is not running or not reachable"), {*engine});
    } else if (!takt::is_ok(reclaimable_bytes(result.output, *kinds, measurement.bytes))) {
        measurement.state = core::MeasureState::kFailed;
        measurement.note = fill(tr("{0} reported something this version of Housewerk cannot read"), {*engine});
    } else {
        measurement.state = core::MeasureState::kMeasured;
        measurement.note = fill(tr("as {0} reports it"), {*engine});
    }
    return measurement;
}

takt::Status register_catalog_handlers(core::Registries& registries) {
    takt::Status status{registries.probes.add(std::make_unique<ContainerDfProbe>())};
    if (takt::is_ok(status)) {
        status = registries.probes.add(std::make_unique<PackageSizeProbe>());
    }
    return status;
}

}  // namespace house::catalog
