// The files that a user or another program may have changed: settings, history, servers, custom items.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "core/catalog/item_json.hpp"
#include "core/store/history.hpp"
#include "core/store/servers.hpp"
#include "core/store/settings.hpp"
#include "takt/core/status.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text{(size > 0U) ? reinterpret_cast<const char*>(data) : "", size};
    const house::Expected<house::core::Settings> settings{house::core::parse_settings(text)};
    if (settings.has_value()) {
        // Settings that were read are written so that they read back the same.
        const std::string written{house::core::serialize_settings(settings.value())};
        const house::Expected<house::core::Settings> again{house::core::parse_settings(written)};
        if (!again.has_value() || (house::core::serialize_settings(again.value()) != written)) {
            std::abort();
        }
    }
    static_cast<void>(house::core::parse_history_entry(text).has_value());
    static_cast<void>(house::core::parse_hosts(text).size());
    std::vector<house::core::Item> items{};
    std::vector<house::core::LoadIssue> issues{};
    if (!takt::is_ok(house::core::parse_items(text, "fuzz", items, issues)) && !items.empty()) {
        std::abort();  // a file that is refused adds nothing
    }
    return 0;
}
