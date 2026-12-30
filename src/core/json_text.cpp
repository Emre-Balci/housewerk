#include "core/json_text.hpp"

#include <utility>

#include "takt/core/status.hpp"

namespace house::core {

takt::Status read_json_string(takt::JsonReader& reader, std::string& value) {
    takt::Span<const char> raw{};
    takt::Status status{reader.read_string(raw)};
    if (takt::is_ok(status)) {
        // Decoding never makes a string longer than its escaped form.
        std::string decoded(raw.size(), '\0');
        const takt::Result<std::size_t> size{takt::unescape(raw, takt::Span<char>{decoded.data(), decoded.size()})};
        if (size.has_value()) {
            decoded.resize(size.value());
            value = std::move(decoded);
        } else {
            status = takt::Status::kInvalidArgument;
        }
    }
    return status;
}

takt::Status read_json_string_list(takt::JsonReader& reader, std::vector<std::string>& values,
                                   const std::size_t max_count) {
    std::vector<std::string> read{};
    const takt::Status status{takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        takt::Status element{takt::Status::kOk};
        if (index >= max_count) {
            element = takt::Status::kResourceLimit;
        } else {
            std::string text{};
            element = read_json_string(reader, text);
            if (takt::is_ok(element)) {
                read.push_back(std::move(text));
            }
        }
        return element;
    })};
    if (takt::is_ok(status)) {
        values = std::move(read);
    }
    return status;
}

}  // namespace house::core
