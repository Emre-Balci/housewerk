#include "core/text.hpp"

#include <array>
#include <cstddef>

namespace house::core {

namespace {

constexpr std::size_t kMaxValues{9};

struct Entry final {
    std::string_view english;
    std::string_view translation;
};

/// The translations, sorted by English text. Empty until translations are loaded.
constexpr std::array<Entry, 0> kTable{};

}  // namespace

std::string_view tr(std::string_view english) noexcept {
    for (const Entry& entry : kTable) {
        if (entry.english == english) {
            return entry.translation;
        }
    }
    return english;
}

std::string fill(std::string_view pattern, std::initializer_list<std::string_view> values) {
    const std::string_view* const first{values.begin()};
    const std::size_t count{values.size() < kMaxValues ? values.size() : kMaxValues};
    std::string out;
    out.reserve(pattern.size());
    std::size_t at{0};
    while (at < pattern.size()) {
        const char c{pattern[at]};
        if (c == '{' && at + 2U < pattern.size() && pattern[at + 2U] == '}' && pattern[at + 1U] >= '0' &&
            pattern[at + 1U] <= '9') {
            const auto index{static_cast<std::size_t>(pattern[at + 1U] - '0')};
            if (index < count) {
                out.append(first[index]);
            } else {
                out.append(pattern.substr(at, 3U));
            }
            at += 3U;
        } else {
            out.push_back(c);
            ++at;
        }
    }
    return out;
}

}  // namespace house::core
