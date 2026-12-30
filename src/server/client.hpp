/// @file client.hpp
/// @brief The client's side of the server protocol (docs/ARCHITECTURE.md, 4.7): requests written, and each line the
///        server sends read into one message. Used by the window's ProcessBackend; tested against the server itself.

#ifndef HOUSE_SERVER_CLIENT_HPP
#define HOUSE_SERVER_CLIENT_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/model/item.hpp"
#include "core/model/measurement.hpp"
#include "core/model/plan.hpp"
#include "core/model/result.hpp"
#include "takt/core/status.hpp"

namespace house::server {

enum class MessageKind : std::uint8_t {
    kHello,   ///< the first line: protocol, version, uid, host
    kEvent,   ///< `event` names it: started (items), measured (index, measurement), snapshot (program),
              ///< item-started (item_id), cleaned (summary)
    kResult,  ///< the end of a request: cancelled for a scan, plan, summary
    kError,   ///< the end of a failed request: error_code, error_message
};

struct ServerMessage final {
    MessageKind kind{MessageKind::kError};
    std::uint64_t id{0U};
    std::string event;
    // hello
    std::uint32_t protocol{0U};
    std::string version;
    std::uint32_t uid{0U};
    std::string host;
    std::string snapshot_tool;  ///< empty when none is set up
    std::string snapshot_program;
    // events and results
    std::vector<core::Item> items;  ///< `started`: display fields only (no handlers)
    std::string item_id;            ///< `item-started`
    std::string program;            ///< `snapshot`: the tool that takes it
    std::size_t index{0U};
    core::Measurement measurement;
    bool cancelled{false};
    bool has_plan{false};
    core::Plan plan;  ///< roots without identity: for showing, never for cleaning
    bool has_summary{false};
    core::Summary summary;
    std::string error_code;
    std::string error_message;
};

/// Reads one line from the server. @return kOk; kInvalidArgument for anything not as the server writes it.
[[nodiscard]] takt::Status decode_server_message(std::string_view line, ServerMessage& message);

/// @return `{"id":ID,"method":"scan","params":{"groups":[...]}}` (no groups: every group).
[[nodiscard]] std::string encode_scan_request(std::uint64_t id, const std::vector<core::Group>& groups);
/// @return the plan request for @p items.
[[nodiscard]] std::string encode_plan_request(std::uint64_t id, const std::vector<std::string>& items, bool dry_run,
                                              bool trash);
/// @return the clean request for the plan the server made with @p plan_id.
[[nodiscard]] std::string encode_clean_request(std::uint64_t id, std::string_view plan_id, bool snapshot);
/// @return a request without params: "cancel" (with the id it cancels) or "shutdown".
[[nodiscard]] std::string encode_cancel_request(std::uint64_t id, std::uint64_t cancelled);
[[nodiscard]] std::string encode_shutdown_request(std::uint64_t id);

}  // namespace house::server

#endif  // HOUSE_SERVER_CLIENT_HPP
