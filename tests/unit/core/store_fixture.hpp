// Small helpers of the store tests: plain files in a test's own temporary folder.

#ifndef HOUSE_TESTS_STORE_FIXTURE_HPP
#define HOUSE_TESTS_STORE_FIXTURE_HPP

#include <sys/stat.h>

#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>

namespace store_test {

[[nodiscard]] inline bool write_text(const std::string& path, const std::string_view text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    if (ok) {
        ok = (std::fwrite(text.data(), 1U, text.size(), stream) == text.size());
        ok = (std::fclose(stream) == 0) && ok;
    }
    return ok;
}

[[nodiscard]] inline bool exists(const std::string& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

[[nodiscard]] inline std::size_t count_char(const std::string_view text, const char character) {
    std::size_t count{0U};
    for (const char c : text) {
        if (c == character) {
            ++count;
        }
    }
    return count;
}

}  // namespace store_test

#endif  // HOUSE_TESTS_STORE_FIXTURE_HPP
