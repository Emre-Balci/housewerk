/// @file command_json_probe.hpp
/// @brief The probe "command-json": the size a program reports in JSON (`conda clean --all --dry-run --json`).
///
/// Parameters: `command` (the program, an absolute path or a name in platform::kSafePath, and its arguments) and
/// `keys` (dotted paths to non-negative numbers of bytes, summed: "tarballs.total_size"). Optional `timeout` in
/// seconds (default 600). A program that is not installed makes the item absent; one that fails, failed. The program
/// runs with the item owner's HOME when the item has an owner and this process is that owner.

#ifndef HOUSE_CORE_HANDLERS_COMMAND_JSON_PROBE_HPP
#define HOUSE_CORE_HANDLERS_COMMAND_JSON_PROBE_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/registry/handlers.hpp"
#include "takt/core/status.hpp"

namespace house::core {

class CommandJsonProbe final : public ProbeHandler {
public:
    [[nodiscard]] std::string_view id() const noexcept override {
        return "command-json";
    }
    [[nodiscard]] takt::Status validate(const Item& item) const override;
    [[nodiscard]] Measurement measure(const Item& item, const EngineContext& context) const override;
};

/// Reads the non-negative integer at the dotted path @p key ("a.b.c": member c of member b of member a) of the JSON
/// object @p json, without recursion (one pass per level). @return kOk with @p value; kNotFound when a member is
/// missing; kInvalidArgument when the JSON or the value is not as expected.
[[nodiscard]] takt::Status read_json_number_at(std::string_view json, std::string_view key, std::uint64_t& value);

}  // namespace house::core

#endif  // HOUSE_CORE_HANDLERS_COMMAND_JSON_PROBE_HPP
