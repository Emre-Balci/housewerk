#include "platform/environment.hpp"

#include <sys/stat.h>
#include <sys/utsname.h>

#include <algorithm>
#include <cstddef>
#include <utility>

#include "platform/paths.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"

extern "C" {
extern char** environ;  // NOLINT(readability-redundant-declaration): POSIX declares it in no header
}

namespace house::platform {

namespace {

constexpr std::size_t kMaxUserDirsBytes{65536U};
/// Bounds the variables one environment can have, against a corrupt or hostile environment block.
constexpr std::size_t kMaxVariables{4096U};

[[nodiscard]] bool is_name_start(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) || ((character >= 'a') && (character <= 'z')) ||
           (character == '_');
}

[[nodiscard]] bool is_name_character(const char character) noexcept {
    return is_name_start(character) || ((character >= '0') && (character <= '9'));
}

/// @return the XDG folder from @p variables[@p name] when it is an absolute path, otherwise @p home + @p fallback.
[[nodiscard]] std::string xdg_folder(const Variables& variables, const char* const name, const std::string& home,
                                     const char* const fallback) {
    std::string folder{home + fallback};
    const auto found{variables.find(name)};
    if (found != variables.end()) {
        Expected<std::string> normalized{normalize_path(found->second)};
        if (normalized.has_value()) {
            folder = normalized.take();
        }
    }
    return folder;
}

/// Appends the value of the variable at @p pattern[@p index] (`$NAME` or `${NAME}`) to @p expanded and moves @p index
/// past it. @return kNotFound for an unset or empty variable, kInvalidArgument for a malformed reference.
[[nodiscard]] takt::Status expand_variable(const std::string_view pattern, std::size_t& index,
                                           const Variables& variables, std::string& expanded) {
    const bool braced{((index + 1U) < pattern.size()) && (pattern[index + 1U] == '{')};
    const std::size_t begin{index + (braced ? 2U : 1U)};
    std::size_t end{begin};
    while ((end < pattern.size()) && is_name_character(pattern[end])) {
        ++end;
    }
    const std::string_view name{pattern.substr(begin, end - begin)};
    takt::Status status{takt::Status::kOk};
    if (name.empty() || !is_name_start(name.front()) ||
        (braced && ((end == pattern.size()) || (pattern[end] != '}')))) {
        status = takt::Status::kInvalidArgument;
    } else {
        const auto found{variables.find(std::string{name})};
        if ((found == variables.end()) || found->second.empty()) {
            status = takt::Status::kNotFound;
        } else {
            expanded += found->second;
            index = end + (braced ? 1U : 0U);
        }
    }
    return status;
}

}  // namespace

Expected<UserEnvironment> make_user_environment(const std::string_view user, const std::string_view home,
                                                const Variables& variables, const std::string_view user_dirs) {
    Expected<std::string> normalized_home{normalize_path(home)};
    Expected<UserEnvironment> result{Expected<UserEnvironment>::failure(takt::Status::kInvalidArgument)};
    if (normalized_home.has_value()) {
        UserEnvironment environment{};
        environment.user = std::string{user};
        environment.home = normalized_home.take();
        // "/" as a home (some system accounts) would make "~/.cache" "//.cache": join without the root's slash.
        const std::string base{(environment.home == "/") ? std::string{} : environment.home};
        environment.config_home = xdg_folder(variables, "XDG_CONFIG_HOME", base, "/.config");
        environment.cache_home = xdg_folder(variables, "XDG_CACHE_HOME", base, "/.cache");
        environment.data_home = xdg_folder(variables, "XDG_DATA_HOME", base, "/.local/share");
        environment.state_home = xdg_folder(variables, "XDG_STATE_HOME", base, "/.local/state");

        environment.variables = variables;
        environment.variables["USER"] = environment.user;
        environment.variables["HOME"] = environment.home;
        environment.variables["XDG_CONFIG_HOME"] = environment.config_home;
        environment.variables["XDG_CACHE_HOME"] = environment.cache_home;
        environment.variables["XDG_DATA_HOME"] = environment.data_home;
        environment.variables["XDG_STATE_HOME"] = environment.state_home;
        for (auto& entry : parse_user_dirs(user_dirs, environment.home)) {
            environment.variables[entry.first] = std::move(entry.second);
        }
        result = Expected<UserEnvironment>::success(std::move(environment));
    }
    return result;
}

Variables parse_user_dirs(const std::string_view text, const std::string_view home) {
    Variables found{};
    std::size_t index{0U};
    // Each pass consumes one line, so the loop ends after at most text.size() + 1 passes.
    while (index < text.size()) {
        const std::size_t end{std::min(text.find('\n', index), text.size())};
        std::string_view line{text.substr(index, end - index)};
        index = end + 1U;
        while (!line.empty() && ((line.front() == ' ') || (line.front() == '\t'))) {
            line.remove_prefix(1U);
        }
        const std::size_t equals{line.find('=')};
        if (line.empty() || (line.front() == '#') || (equals == std::string_view::npos)) {
            continue;
        }
        const std::string_view name{line.substr(0U, equals)};
        std::string_view value{line.substr(equals + 1U)};
        while (!value.empty() && ((value.back() == ' ') || (value.back() == '\t') || (value.back() == '\r'))) {
            value.remove_suffix(1U);
        }
        if ((value.size() < 2U) || (value.front() != '"') || (value.back() != '"') || (name.substr(0U, 4U) != "XDG_")) {
            continue;
        }
        value = value.substr(1U, value.size() - 2U);
        std::string path{};
        constexpr std::string_view kHome{"$HOME"};
        if ((value.substr(0U, kHome.size()) == kHome) &&
            ((value.size() == kHome.size()) || (value[kHome.size()] == '/'))) {
            path = std::string{home} + std::string{value.substr(kHome.size())};
        } else if (!value.empty() && (value.front() == '/')) {
            path = std::string{value};
        } else {
            continue;
        }
        Expected<std::string> normalized{normalize_path(path)};
        if (normalized.has_value()) {
            found[std::string{name}] = normalized.take();
        }
    }
    return found;
}

std::string read_user_dirs(const std::string_view config_home) {
    const std::string file{join_path(config_home, "user-dirs.dirs")};
    // Only a regular file: opening a FIFO would block until a writer comes, and as root this reads files that the
    // user controls. A link to a regular file is read like the file, as xdg-user-dirs does.
    struct stat info{};
    if ((::stat(file.c_str(), &info) != 0) || !S_ISREG(info.st_mode)) {
        return std::string{};
    }
    std::string text(kMaxUserDirsBytes, '\0');
    const takt::Result<std::size_t> read{
        takt::read_text_file(file.c_str(), takt::Span<char>{text.data(), text.size()})};
    text.resize(read.value_or(0U));
    return text;
}

Variables process_variables() {
    Variables variables{};
    // environ is a NULL-terminated array; kMaxVariables bounds the walk.
    for (std::size_t index{0U}; (index < kMaxVariables) && (environ != nullptr) && (environ[index] != nullptr);
         ++index) {
        const std::string_view entry{environ[index]};
        const std::size_t equals{entry.find('=')};
        if ((equals != std::string_view::npos) && (equals > 0U)) {
            variables.emplace(std::string{entry.substr(0U, equals)}, std::string{entry.substr(equals + 1U)});
        }
    }
    return variables;
}

Expected<std::string> expand_path(const std::string_view pattern, const UserEnvironment& environment) {
    takt::Status status{takt::Status::kOk};
    std::string expanded{};
    std::size_t index{0U};
    if (!pattern.empty() && (pattern.front() == '~')) {
        if ((pattern.size() == 1U) || (pattern[1U] == '/')) {
            expanded = environment.home;
            index = 1U;
        } else {
            status = takt::Status::kInvalidArgument;  // ~user: another account's home is never implied
        }
    }
    // Each pass consumes at least one character of the pattern.
    while (takt::is_ok(status) && (index < pattern.size())) {
        if (pattern[index] == '$') {
            status = expand_variable(pattern, index, environment.variables, expanded);
        } else {
            expanded += pattern[index];
            ++index;
        }
    }
    Expected<std::string> result{Expected<std::string>::failure(takt::Status::kInvalidArgument)};
    if (!takt::is_ok(status)) {
        result = Expected<std::string>::failure(status);
    } else {
        result = normalize_path(expanded);
    }
    return result;
}

std::string host_name() {
    struct utsname names{};
    return (::uname(&names) == 0) ? std::string{static_cast<const char*>(names.nodename)} : std::string{"unknown"};
}

}  // namespace house::platform
