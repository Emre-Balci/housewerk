#include "core/handlers/size_probe.hpp"

#include <cstdint>

#include "core/handlers/resolve.hpp"
#include "core/text.hpp"
#include "platform/expected.hpp"
#include "platform/fs_walk.hpp"
#include "platform/mounts.hpp"
#include "platform/paths.hpp"

namespace house::core {

namespace {

constexpr std::int64_t kSecondsPerDay{86400};
/// Parents tried when looking for the existing folder of a path: as deep as a path may be.
constexpr std::size_t kMaxParents{512U};

/// @return the literal part of @p path: up to the component before the first wildcard.
[[nodiscard]] std::string literal_part(const std::string& path) {
    std::string literal{};
    std::size_t start{1U};
    while (start < path.size()) {
        std::size_t end{path.find('/', start)};
        if (end == std::string::npos) {
            end = path.size();
        }
        const std::string_view component{std::string_view{path}.substr(start, end - start)};
        if (platform::has_wildcard(component) || (component == "**")) {
            break;
        }
        literal += '/';
        literal += component;
        start = end + 1U;
    }
    return literal.empty() ? std::string{"/"} : literal;
}

}  // namespace

takt::Status SizeProbe::validate(const Item& item) const {
    bool valid{!item.paths.empty() && item.probe.parameters.all().empty()};
    for (const std::string& path : item.paths) {
        valid = valid && is_item_path(path);
    }
    return valid ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

std::string SizeProbe::lane(const Item& item, const EngineContext& context) const {
    std::string lane{"size"};
    const platform::UserEnvironment* const environment{environment_for(item, context)};
    if ((environment != nullptr) && !item.paths.empty()) {
        const Expected<std::string> expanded{platform::expand_path(item.paths.front(), *environment)};
        if (expanded.has_value()) {
            std::string folder{literal_part(expanded.value())};
            for (std::size_t round{0U}; round < kMaxParents; ++round) {
                const takt::Result<std::uint64_t> device{platform::device_of(folder)};
                if (device.has_value()) {
                    lane = "fs:" + std::to_string(device.value());
                    break;
                }
                if (folder == "/") {
                    break;
                }
                folder = std::string{platform::parent_of(folder)};
            }
        }
    }
    return lane;
}

Measurement SizeProbe::measure(const Item& item, const EngineContext& context) const {
    Measurement measurement{};
    const ResolvedPaths resolved{resolve_paths(item, context)};
    if (resolved.matches.empty()) {
        measurement.state = resolved.errors ? MeasureState::kFailed : MeasureState::kAbsent;
        if (resolved.errors && !resolved.skipped.empty()) {
            measurement.note = resolved.skipped.front().detail;
        }
        return measurement;
    }
    bool partial{resolved.errors};
    for (const std::string& match : resolved.matches) {
        if (context.cancelled()) {
            measurement.state = MeasureState::kCancelled;
            return measurement;
        }
        platform::WalkOptions walk{};
        walk.cancel = context.cancel;
        walk.include_root = item.action.id != "delete-contents";
        if (item.min_age_days != 0U) {
            walk.newer_than = context.now_unix - (static_cast<std::int64_t>(item.min_age_days) * kSecondsPerDay);
        }
        platform::TreeStats stats{};
        const takt::Status status{platform::measure_tree(match, walk, stats)};
        if (stats.cancelled) {
            measurement.state = MeasureState::kCancelled;
            return measurement;
        }
        partial = partial || !takt::is_ok(status) || !stats.complete();
        // Files with links outside count as what they hold: "up to", since they are freed only when every link
        // goes (a snap and snapd's cached copy, a package store and a project).
        measurement.bytes += stats.bytes + stats.shared_bytes;
        measurement.files += stats.files;
        measurement.upper_bound = measurement.upper_bound || (stats.shared_bytes != 0U);
        if (measurement.device == 0U) {
            const takt::Result<std::uint64_t> device{platform::device_of(match)};
            measurement.device = device.value_or(0U);
        }
    }
    measurement.state = partial ? MeasureState::kPartial : MeasureState::kMeasured;
    if (partial) {
        measurement.note = std::string{tr("some of it could not be read")};
    }
    return measurement;
}

}  // namespace house::core
