// Editing a settings file with comments that belongs to another program (a VS Code setting): whatever is in it, an edit
// either refuses or gives a file in which the value is found again.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "core/store/jsonc.hpp"
#include "takt/core/status.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text{(size > 0U) ? reinterpret_cast<const char*>(data) : "", size};
    constexpr std::string_view kKey{"files.maxMemory"};
    constexpr std::string_view kValue{"4096"};
    const house::Expected<std::string> changed{house::core::set_jsonc_member(text, kKey, kValue)};
    if (changed.has_value()) {
        const std::string& result{changed.value()};
        house::core::JsoncMember member{};
        if (!takt::is_ok(house::core::find_jsonc_member(result, kKey, member)) || !member.found ||
            (member.value_begin > member.value_end) || (member.value_end > result.size()) ||
            (result.compare(member.value_begin, member.value_end - member.value_begin, kValue) != 0)) {
            std::abort();
        }
    }
    return 0;
}
