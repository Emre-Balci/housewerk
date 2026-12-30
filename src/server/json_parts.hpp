/// @file json_parts.hpp
/// @brief Readers of the parts of a plan as JSON (a root, a command, an edit), shared by the worker's codec and the
///        window's client of the server. Members a reader does not know are skipped; a missing member keeps its
///        default (the shapes for display carry no root identity, the worker's do).

#ifndef HOUSE_SERVER_JSON_PARTS_HPP
#define HOUSE_SERVER_JSON_PARTS_HPP

#include <vector>

#include "core/model/plan.hpp"
#include "takt/core/status.hpp"
#include "takt/json/json_reader.hpp"

namespace house::server {

[[nodiscard]] takt::Status read_root(takt::JsonReader& reader, core::PlannedRoot& root);
[[nodiscard]] takt::Status read_command(takt::JsonReader& reader, core::PlannedCommand& command);
[[nodiscard]] takt::Status read_edit(takt::JsonReader& reader, core::PlannedEdit& edit);
[[nodiscard]] takt::Status read_roots(takt::JsonReader& reader, std::vector<core::PlannedRoot>& roots);
[[nodiscard]] takt::Status read_commands(takt::JsonReader& reader, std::vector<core::PlannedCommand>& commands);
[[nodiscard]] takt::Status read_edits(takt::JsonReader& reader, std::vector<core::PlannedEdit>& edits);

}  // namespace house::server

#endif  // HOUSE_SERVER_JSON_PARTS_HPP
