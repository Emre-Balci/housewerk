/// @file jsonc.hpp
/// @brief Changing one top-level setting in a JSON file that people edit by hand: VS Code's settings.json allows
///        comments and trailing commas (JSONC). Only the setting's value is replaced, or one member is added before
///        the closing brace; every other byte of the file stays as it was.

#ifndef HOUSE_CORE_STORE_JSONC_HPP
#define HOUSE_CORE_STORE_JSONC_HPP

#include <cstddef>
#include <string>
#include <string_view>

#include "platform/expected.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// Where a top-level member is, if anywhere.
struct JsoncMember final {
    bool found{false};
    std::size_t value_begin{0U};  ///< the first byte of the value
    std::size_t value_end{0U};    ///< one past its last byte
};

/// Looks for the member @p key of the top-level object of @p text (comments and trailing commas allowed).
/// @return kOk with @p member; kInvalidArgument when @p text is not an object.
[[nodiscard]] takt::Status find_jsonc_member(std::string_view text, std::string_view key, JsoncMember& member);

/// @return @p text with the top-level member @p key set to @p value (JSON text: `1024`, `"x"`, `true`): its value
///         replaced when present, else the member added after the last one. An empty or blank text becomes an object
///         with that member alone. kInvalidArgument when @p text is not an object.
[[nodiscard]] Expected<std::string> set_jsonc_member(std::string_view text, std::string_view key,
                                                     std::string_view value);

/// Sets @p key to @p value in the settings file @p path: read without following a link (a link is refused: it may
/// point into a dotfiles repository, and replacing it would break that), changed by set_jsonc_member(), and written
/// back atomically with the file's own permissions. @return kOk; kNotFound when it is missing; kInvalidArgument when
/// it is not a regular file or not a JSON object; the errors of reading and writing.
[[nodiscard]] takt::Status apply_jsonc_edit(std::string_view path, std::string_view key, std::string_view value);

}  // namespace house::core

#endif  // HOUSE_CORE_STORE_JSONC_HPP
