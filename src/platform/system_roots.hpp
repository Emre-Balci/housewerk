/// @file system_roots.hpp
/// @brief Where the system's own files are: `/proc`, `/sys`, `/etc`, normally at `/`.
///
/// Every reader of system files (users, mounts, /proc, cgroups) takes a SystemRoots, so tests can point it at a
/// fixture tree that holds a captured `/proc/self/mountinfo`, `/etc/passwd` and so on. Production code uses the
/// default, whose prefix is empty.

#ifndef HOUSE_PLATFORM_SYSTEM_ROOTS_HPP
#define HOUSE_PLATFORM_SYSTEM_ROOTS_HPP

#include <string>
#include <string_view>

namespace house::platform {

struct SystemRoots final {
    /// Prepended to every system path: empty on the real system, a fixture folder (no trailing slash) in tests.
    std::string prefix;

    /// @return where the system file @p absolute ("/proc/meminfo") is read from.
    [[nodiscard]] std::string path(const std::string_view absolute) const {
        std::string full{prefix};
        full += absolute;
        return full;
    }
};

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_SYSTEM_ROOTS_HPP
