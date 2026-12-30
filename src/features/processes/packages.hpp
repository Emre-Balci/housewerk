/// @file packages.hpp
/// @brief Whether an executable belongs to an installed package (`dpkg -S`, `rpm -qf`, `pacman -Qo`), cached per
///        path: the rules ask only for the few programs that run from unusual places or listen on a port.

#ifndef HOUSE_FEATURES_PROCESSES_PACKAGES_HPP
#define HOUSE_FEATURES_PROCESSES_PACKAGES_HPP

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace house::processes {

enum class Ownership : std::uint8_t {
    kPackaged,
    kNotPackaged,
    kUnknown,  ///< no package manager, or it did not answer
};

/// Runs a program (arguments[0] an absolute path) and @return whether it exited with 0; false with @p ran false
/// when it could not run or timed out.
using OwnerQuery = std::function<bool(const std::vector<std::string>& arguments, bool& ran)>;

class PackageLookup final {
public:
    /// Finds the package manager on the safe PATH; @p query runs it (a fake in tests; empty: run_program).
    explicit PackageLookup(OwnerQuery query = {});
    /// With a given package manager program ("/usr/bin/dpkg"...), for tests.
    PackageLookup(std::string manager, OwnerQuery query);

    /// @return whether @p path is owned by a package. Asks once per path.
    [[nodiscard]] Ownership owner(const std::string& path);

private:
    [[nodiscard]] Ownership ask(const std::string& path);

    std::string manager_;  ///< the program's absolute path; empty when there is none
    OwnerQuery query_;
    std::map<std::string, Ownership> cache_;
};

}  // namespace house::processes

#endif  // HOUSE_FEATURES_PROCESSES_PACKAGES_HPP
