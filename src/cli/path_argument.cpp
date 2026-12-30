#include "cli/path_argument.hpp"

#include <unistd.h>

#include <array>

#include "platform/environment.hpp"
#include "platform/fs_delete.hpp"
#include "platform/paths.hpp"

namespace house::cli {

std::string absolute_path_argument(const std::string& text) {
    std::string path{text};
    if (path.empty() || (path.front() != '/')) {
        std::array<char, 4096U> buffer{};
        if (::getcwd(buffer.data(), buffer.size()) == nullptr) {
            return std::string{};
        }
        path = std::string{buffer.data()} + "/" + path;
    }
    const Expected<std::string> normalized{platform::normalize_path(path)};
    if (!normalized.has_value()) {
        return std::string{};
    }
    const Expected<std::string> real{platform::real_path_of(normalized.value())};
    return real.has_value() ? real.value() : normalized.value();
}

std::string default_folder_argument() {
    std::string path{"/"};
    if (::geteuid() != 0U) {
        const platform::Variables variables{platform::process_variables()};
        const auto home{variables.find("HOME")};
        if ((home != variables.end()) && !home->second.empty()) {
            path = home->second;
        }
    }
    return path;
}

}  // namespace house::cli
