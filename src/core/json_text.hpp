/// @file json_text.hpp
/// @brief Reading JSON strings into std::string and writing documents of any size, on top of taktwerk's
///        allocation-free JsonReader and JsonWriter.

#ifndef HOUSE_CORE_JSON_TEXT_HPP
#define HOUSE_CORE_JSON_TEXT_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/json/json_reader.hpp"
#include "takt/json/json_writer.hpp"

namespace house::core {

/// @return a reader's view of @p text, which must outlive it.
[[nodiscard]] inline takt::Span<const char> json_span(const std::string_view text) noexcept {
    return takt::Span<const char>{text.data(), text.size()};
}

/// @return true when the member name @p name is @p expected.
[[nodiscard]] inline bool json_name_is(const takt::Span<const char> name, const std::string_view expected) noexcept {
    return std::string_view{name.data(), name.size()} == expected;
}

/// Reads a string value, escapes decoded. @return kOk, kInvalidArgument (not a string, bad escape).
[[nodiscard]] takt::Status read_json_string(takt::JsonReader& reader, std::string& value);

/// Reads an array of strings, at most @p max_count of them. @return kOk, kInvalidArgument (not an array of strings),
///         kResourceLimit (too many).
[[nodiscard]] takt::Status read_json_string_list(takt::JsonReader& reader, std::vector<std::string>& values,
                                                 std::size_t max_count);

/// Largest document written: far above any settings file or history line.
constexpr std::size_t kMaxJsonDocument{static_cast<std::size_t>(64U) * 1024U * 1024U};

/// Writes a document with @p fill(writer) into a buffer that doubles until it fits (bounded by kMaxJsonDocument).
/// @p indent is the writer's indent (0 = compact). @return the text; empty when @p fill failed or it is too large.
// fill is called again with a larger buffer, so it is never forwarded (moved from).
template <typename Fill>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward): see above
[[nodiscard]] std::string write_json(const std::uint32_t indent, Fill&& fill) {
    std::string text{};
    std::size_t capacity{4096U};
    bool retry{true};
    // The capacity doubles each pass, from 4 KiB to kMaxJsonDocument: at most 15 passes.
    for (std::size_t pass{0U}; retry && (pass < 16U) && (capacity <= kMaxJsonDocument); ++pass) {
        std::vector<char> buffer(capacity);
        takt::JsonWriter writer{takt::Span<char>{buffer}, indent};
        fill(writer);
        const takt::Result<std::size_t> size{writer.finish()};
        if (size.has_value()) {
            text.assign(buffer.data(), size.value());
            retry = false;
        } else if (size.status() == takt::Status::kOutOfRange) {
            capacity *= 2U;
        } else {
            retry = false;
        }
    }
    return text;
}

}  // namespace house::core

#endif  // HOUSE_CORE_JSON_TEXT_HPP
