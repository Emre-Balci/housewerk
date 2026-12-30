/// @file settings.hpp
/// @brief The user's settings: what is ticked, the project folders to scan, the display choices.
///
/// Stored as JSON (`settings.json`, docs/ARCHITECTURE.md section 7). The file may be edited by hand and may come from a
/// newer Housewerk: keys that are not known are skipped, and a file of a newer schema is refused rather than
/// misread (and then overwritten, losing what the newer version stored).

#ifndef HOUSE_CORE_STORE_SETTINGS_HPP
#define HOUSE_CORE_STORE_SETTINGS_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/expected.hpp"
#include "takt/core/status.hpp"

namespace house::core {

/// The schema this version reads and writes.
constexpr std::uint32_t kSettingsSchema{1U};
/// Largest settings file read.
constexpr std::size_t kMaxSettingsBytes{static_cast<std::size_t>(1U) << 20U};

struct Settings final {
    // Not `= default`: the theme's default text must not make the constructor potentially throwing (Expected needs
    // that), and "dark" fits the string's own buffer, so nothing is allocated.
    Settings() noexcept : theme{"dark"} {}

    /// Item ids the user ticked although they are not ticked by default, and unticked although they are.
    std::vector<std::string> checked;
    std::vector<std::string> unchecked;
    /// Folders scanned for stale build output (target/, node_modules/...).
    std::vector<std::string> project_folders;
    /// Files younger than this many days are kept by default; 0 keeps nothing back.
    std::uint32_t default_min_age_days{0U};
    /// Show the items whose files are not on this machine.
    bool show_absent{false};
    std::string theme;
    /// The opt-in weekly check for a newer Housewerk (features/update): off until the user turns it on, and the time
    /// of the last check made for it (seconds since the epoch, 0 for never).
    bool update_check{false};
    /// Large, old and duplicate files of the user's folders as cleaner items (features/finder): off until the user
    /// turns it on, because finding duplicates reads the files.
    bool finder_items{false};
    std::int64_t last_update_check{0};
    std::uint32_t schema{kSettingsSchema};
};

/// Reads settings from JSON text. Missing keys keep their defaults.
/// @return kInvalidArgument for malformed JSON, a top level that is not an object, or a key of a known name with the
///         wrong type; kNotSupported for a schema newer than kSettingsSchema; kResourceLimit for too many entries.
[[nodiscard]] Expected<Settings> parse_settings(std::string_view json);

/// @return @p settings as pretty JSON (always with the current schema number).
[[nodiscard]] std::string serialize_settings(const Settings& settings);

/// Reads the settings file at @p path. A missing file is not an error: it gives the defaults.
/// @return the errors of read_small_file() (except kNotFound) and of parse_settings().
[[nodiscard]] Expected<Settings> load_settings(std::string_view path);

/// Writes @p settings to @p path atomically with mode 0600.
[[nodiscard]] takt::Status save_settings(std::string_view path, const Settings& settings);

}  // namespace house::core

#endif  // HOUSE_CORE_STORE_SETTINGS_HPP
