/// @file exclusions.hpp
/// @brief The user's exclusions (exclusions.txt): paths and items kept out of every clean.
///
/// One entry per line, UTF-8, a byte order mark and CR-LF line ends accepted, `#` starts a comment line, blank lines
/// are skipped, spaces around an entry are trimmed:
/// - a path (`~`, `$NAME` and `${NAME}` expanded for the user; `*`, `?` and `[...]` allowed in any component,
///   matching hidden names too, since excluding more is the safe side) keeps that path and everything below it out of
///   every clean; a folder above it is never deleted as a whole either;
/// - `item:<id>` (the prefix in any case) hides an item: without an instance it hides every instance
///   (`item:user.cache.pip` hides `user.cache.pip@ana`), with one only that one.
/// Lines that are neither (a relative path, `..`, a `**` component, an invalid id) are ignored and reported with
/// their line number, so the window and `housewerk exclusions` can show them.

#ifndef HOUSE_CORE_GUARDS_EXCLUSIONS_HPP
#define HOUSE_CORE_GUARDS_EXCLUSIONS_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/environment.hpp"

namespace house::core {

struct IgnoredLine final {
    std::uint32_t line{0U};  ///< counted from 1
    std::string text;
    std::string reason;
};

class Exclusions final {
public:
    /// The most entries read from one file; further lines are ignored (and reported once).
    static constexpr std::size_t kMaxEntries{10000U};

    /// Parses @p text, expanding variables for @p environment.
    [[nodiscard]] static Exclusions parse(std::string_view text, const platform::UserEnvironment& environment);

    /// Adds one path pattern (already expanded and normalized). @return false when it is not usable.
    bool add_path(std::string_view pattern);
    /// Adds one item id or base id. @return false when it is not a valid id.
    bool add_item(std::string_view id);

    /// @return true when @p path (normalized) is an excluded path or lies below one.
    [[nodiscard]] bool excludes_path(std::string_view path) const;
    /// @return true when an excluded path lies strictly below @p path (normalized): deleting @p path as a whole, or
    ///         emptying it, would reach it.
    [[nodiscard]] bool contains_excluded(std::string_view path) const;
    /// @return true when the item @p id is excluded.
    [[nodiscard]] bool excludes_item(std::string_view id) const noexcept;

    [[nodiscard]] const std::vector<std::string>& paths() const noexcept {
        return paths_;
    }
    [[nodiscard]] const std::vector<std::string>& items() const noexcept {
        return items_;
    }
    [[nodiscard]] const std::vector<IgnoredLine>& ignored() const noexcept {
        return ignored_;
    }

private:
    std::vector<std::string> paths_;
    std::vector<std::string> items_;
    std::vector<IgnoredLine> ignored_;
};

}  // namespace house::core

#endif  // HOUSE_CORE_GUARDS_EXCLUSIONS_HPP
