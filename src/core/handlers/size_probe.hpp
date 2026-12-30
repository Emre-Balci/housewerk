/// @file size_probe.hpp
/// @brief The probe "size": the space on disk of what the item's paths match, with its age limit. Files with hard
///        links outside the item count too, and make the size "up to": they are freed only when every link goes.
///
/// Its lane is the file system of the item's first path (the longest existing folder of its literal part), so each
/// disk is read by one thread at a time; items whose paths cannot be expanded share one lane.

#ifndef HOUSE_CORE_HANDLERS_SIZE_PROBE_HPP
#define HOUSE_CORE_HANDLERS_SIZE_PROBE_HPP

#include <string>
#include <string_view>

#include "core/registry/handlers.hpp"

namespace house::core {

class SizeProbe final : public ProbeHandler {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "size";
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override;
    [[nodiscard]] Measurement measure(const Item& item, const EngineContext& context) const override;
    [[nodiscard]] std::string lane(const Item& item, const EngineContext& context) const override;
};

}  // namespace house::core

#endif  // HOUSE_CORE_HANDLERS_SIZE_PROBE_HPP
