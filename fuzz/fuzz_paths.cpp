// The paths that the delete guards compare: a normalised path stays as it is, and is below its own parent.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "core/guards/path_match.hpp"
#include "platform/paths.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text{(size > 0U) ? reinterpret_cast<const char*>(data) : "", size};
    const house::Expected<std::string> normal{house::platform::normalize_path(text)};
    if (normal.has_value()) {
        const std::string& path{normal.value()};
        const house::Expected<std::string> again{house::platform::normalize_path(path)};
        const bool below_parent{(path == "/") || house::platform::is_inside(path, house::platform::parent_of(path))};
        if (!again.has_value() || (again.value() != path) || !below_parent) {
            std::abort();
        }
    }
    // The first line is a pattern, the rest a path.
    const std::size_t cut{text.find('\n')};
    if (cut != std::string_view::npos) {
        const std::string_view pattern{text.substr(0U, cut)};
        const std::string_view path{text.substr(cut + 1U)};
        static_cast<void>(house::core::guards_detail::component_matches(pattern, path));
        static_cast<void>(house::core::guards_detail::at_or_below(house::core::guards_detail::split_components(pattern),
                                                                  house::core::guards_detail::split_components(path)));
    }
    return 0;
}
