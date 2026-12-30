#include "platform/glob.hpp"

#include <dirent.h>
#include <fnmatch.h>
#include <sys/stat.h>

#include <algorithm>
#include <utility>

#include "platform/paths.hpp"

namespace house::platform {

namespace {

/// Bounds the entries read from one folder, against a folder that keeps growing while it is read.
constexpr std::size_t kMaxEntriesPerFolder{1000000U};

[[nodiscard]] std::vector<std::string_view> split_components(const std::string_view path) {
    std::vector<std::string_view> components{};
    std::size_t index{1U};
    while (index < path.size()) {
        const std::size_t end{std::min(path.find('/', index), path.size())};
        components.push_back(path.substr(index, end - index));
        index = end + 1U;
    }
    return components;
}

/// @return the names in @p folder (not "." and ".."); empty when it cannot be read.
[[nodiscard]] std::vector<std::string> list_names(const std::string& folder) {
    std::vector<std::string> names{};
    DIR* const stream{::opendir(folder.c_str())};
    if (stream != nullptr) {
        // readdir() is safe on a stream no other thread uses (glibc and musl say so); each call here opens its own.
        for (const dirent* entry{::readdir(stream)};  // NOLINT(concurrency-mt-unsafe): own stream, see above
             (entry != nullptr) && (names.size() < kMaxEntriesPerFolder);
             entry = ::readdir(stream)) {  // NOLINT(concurrency-mt-unsafe): own stream, see above
            const std::string_view name{static_cast<const char*>(entry->d_name)};
            if ((name != ".") && (name != "..")) {
                names.emplace_back(name);
            }
        }
        static_cast<void>(::closedir(stream));  // the entries are read: a failed close changes nothing
    }
    return names;
}

/// @return true when @p path is a real folder (not a link to one); @p device receives its file system.
[[nodiscard]] bool is_real_folder(const std::string& path, dev_t& device) noexcept {
    struct stat info{};
    const bool folder{(::lstat(path.c_str(), &info) == 0) && S_ISDIR(info.st_mode)};
    device = info.st_dev;
    return folder;
}

[[nodiscard]] bool exists_no_follow(const std::string& path) noexcept {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

/// A path while the pattern is matched. Every folder on it is trusted: a literal component, or a real folder that a
/// wildcard or `**` matched.
struct Candidate final {
    std::string path;
};

/// @return true when @p path is a folder, following a link; @p device receives its file system.
[[nodiscard]] bool is_folder(const std::string& path, dev_t& device) noexcept {
    struct stat info{};
    const bool folder{(::stat(path.c_str(), &info) == 0) && S_ISDIR(info.st_mode)};
    device = info.st_dev;
    return folder;
}

class Matcher final {
public:
    explicit Matcher(const GlobLimits& limits) noexcept : limits_{limits} {}

    /// Adds @p start and every folder below it that `**` may stand for, up to the depth limit. @p start is trusted
    /// (it may be a literal link such as a home that is a link); the folders below it must be real folders on its
    /// file system.
    void add_recursive(const std::string& start, std::vector<Candidate>& out) {
        dev_t device{};
        if (!is_folder(start, device)) {
            push(out, start);  // zero folders: "a/**/x" still names "a/x"
            return;
        }
        std::vector<std::pair<std::string, std::uint32_t>> pending{{start, 0U}};
        // Each pass removes one folder and adds its subfolders; the match limit bounds the total.
        while (!pending.empty() && !overflow_) {
            const std::pair<std::string, std::uint32_t> current{std::move(pending.back())};
            pending.pop_back();
            push(out, current.first);
            if (current.second >= limits_.max_depth) {
                continue;
            }
            for (const std::string& name : list_names(current.first)) {
                if (name.front() == '.') {
                    continue;  // like `*`, `**` does not match a hidden name
                }
                const std::string child{join_path(current.first, name)};
                dev_t child_device{};
                if (is_real_folder(child, child_device) && (child_device == device)) {
                    pending.emplace_back(child, current.second + 1U);
                }
            }
        }
    }

    /// Adds the entries of @p folder whose names match @p component.
    void add_matches(const std::string& folder, const std::string& component, std::vector<Candidate>& out) {
        for (const std::string& name : list_names(folder)) {
            if (::fnmatch(component.c_str(), name.c_str(), FNM_PERIOD) == 0) {
                push(out, join_path(folder, name));
            }
        }
    }

    void push(std::vector<Candidate>& out, std::string path) {
        if (out.size() >= limits_.max_matches) {
            overflow_ = true;
        } else {
            out.push_back(Candidate{std::move(path)});
        }
    }

    [[nodiscard]] bool overflow() const noexcept {
        return overflow_;
    }

private:
    GlobLimits limits_;
    bool overflow_{false};
};

/// One step of the match: the paths that @p component makes of @p current. Before the next component enters them as
/// folders (when @p last is false), a path that a wildcard produced must be a real folder, not a link to one; literal
/// paths may be links (see glob.hpp), and `**` only produces its trusted start and real folders.
[[nodiscard]] std::vector<Candidate> advance(Matcher& matcher, const std::vector<Candidate>& current,
                                             const std::string& component, const bool last) {
    std::vector<Candidate> next{};
    for (const Candidate& candidate : current) {
        if (component == "**") {
            matcher.add_recursive(candidate.path, next);
        } else if (has_wildcard(component)) {
            matcher.add_matches(candidate.path, component, next);
        } else {
            matcher.push(next, join_path(candidate.path, component));
        }
        if (matcher.overflow()) {
            break;
        }
    }
    if ((!last) && (component != "**") && has_wildcard(component)) {
        std::vector<Candidate> kept{};
        for (Candidate& candidate : next) {
            dev_t device{};
            if (is_real_folder(candidate.path, device)) {
                kept.push_back(std::move(candidate));
            }
        }
        next = std::move(kept);
    }
    return next;
}

}  // namespace

Expected<std::vector<std::string>> expand_glob(const std::string_view pattern, const GlobLimits& limits) {
    const Expected<std::string> normalized{normalize_path(pattern)};
    if (!normalized.has_value() || (normalized.value() != pattern)) {
        return Expected<std::vector<std::string>>::failure(takt::Status::kInvalidArgument);
    }
    const std::vector<std::string_view> components{split_components(pattern)};
    Matcher matcher{limits};
    std::vector<Candidate> current{Candidate{"/"}};
    for (std::size_t index{0U}; (index < components.size()) && !current.empty() && !matcher.overflow(); ++index) {
        current = advance(matcher, current, std::string{components[index]}, (index + 1U) == components.size());
    }
    if (matcher.overflow()) {
        return Expected<std::vector<std::string>>::failure(takt::Status::kResourceLimit);
    }
    std::vector<std::string> found{};
    for (Candidate& candidate : current) {
        if (exists_no_follow(candidate.path)) {
            found.push_back(std::move(candidate.path));
        }
    }
    std::sort(found.begin(), found.end());
    found.erase(std::unique(found.begin(), found.end()), found.end());
    return Expected<std::vector<std::string>>::success(std::move(found));
}

}  // namespace house::platform
