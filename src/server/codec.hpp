/// @file codec.hpp
/// @brief The engine's plans and results as JSON, for the per-user worker and the server protocol (ARCHITECTURE.md 4.7).
///
/// An item plan travels from root's engine to the worker running as the item's owner, and its result travels back.
/// The worker does not trust what it receives: it checks every root with its own guards and the walker checks each
/// root's identity, exactly as for a plan made in its own process.

#ifndef HOUSE_SERVER_CODEC_HPP
#define HOUSE_SERVER_CODEC_HPP

#include <cstdint>
#include <string>
#include <string_view>

#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "takt/core/status.hpp"

namespace house::server {

inline constexpr std::uint32_t kSchema{1U};

/// A request to the worker: clean @p plan at the time @p now_unix (the root engine's clock, for the age limit).
struct WorkerRequest final {
    core::ItemPlan plan;
    std::int64_t now_unix{0};
};

/// @return the request as one line of compact JSON.
[[nodiscard]] std::string encode_worker_request(const WorkerRequest& request);
/// Parses a request. @return kOk; kInvalidArgument for anything not as encode_worker_request writes it;
///         kNotSupported for a newer schema.
[[nodiscard]] takt::Status decode_worker_request(std::string_view json, WorkerRequest& request);

/// @return the result as one line of compact JSON.
[[nodiscard]] std::string encode_item_result(const core::ItemResult& result);
/// Parses a result. @return kOk, kInvalidArgument or kNotSupported.
[[nodiscard]] takt::Status decode_item_result(std::string_view json, core::ItemResult& result);

}  // namespace house::server

#endif  // HOUSE_SERVER_CODEC_HPP
