/// @file settings_store.hpp
/// @brief Loading and saving the user's settings, exclusions and custom items for the settings panel, on a worker
///        thread: the window's thread never touches a file. The panel asks, and polls the results each frame.
///
/// The files are the window's own user's (user_locations of that user), even when the engine runs as root: the
/// window never does. Each file is written atomically with mode 0600; the config folder is made with mode 0700.

#ifndef HOUSE_GUI_SETTINGS_STORE_HPP
#define HOUSE_GUI_SETTINGS_STORE_HPP

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/registry/registry.hpp"
#include "core/store/locations.hpp"
#include "core/store/settings.hpp"
#include "platform/environment.hpp"

namespace house::gui {

/// The text of the empty custom items file, which the editor shows when there is none yet.
inline constexpr const char* kEmptyCustomItems{"{\"schema\": 1, \"items\": []}\n"};

/// The part of the settings the panel edits. The ticks, the theme and the schema are not here: they are kept as the
/// file has them.
struct SettingsEdit final {
    std::vector<std::string> project_folders;
    std::uint32_t default_min_age_days{0U};
    bool show_absent{false};
    bool finder_items{false};

    [[nodiscard]] bool operator==(const SettingsEdit& other) const {
        return (project_folders == other.project_folders) && (default_min_age_days == other.default_min_age_days) &&
               (show_absent == other.show_absent) && (finder_items == other.finder_items);
    }
    [[nodiscard]] bool operator!=(const SettingsEdit& other) const {
        return !(*this == other);
    }
};

/// Everything the panel shows and edits.
struct SettingsDocument final {
    SettingsEdit settings;
    std::string exclusions;    ///< the text of exclusions.txt (empty when there is none)
    std::string custom_items;  ///< the text of custom-items.json (kEmptyCustomItems when there is none)

    [[nodiscard]] bool operator==(const SettingsDocument& other) const {
        return (settings == other.settings) && (exclusions == other.exclusions) && (custom_items == other.custom_items);
    }
    [[nodiscard]] bool operator!=(const SettingsDocument& other) const {
        return !(*this == other);
    }
};

/// What a save writes: the parts that changed, the others are left alone.
struct SaveRequest final {
    bool write_settings{false};
    SettingsEdit settings;
    bool write_exclusions{false};
    std::string exclusions;
    bool write_custom_items{false};
    std::string custom_items;
};

/// What the worker knows after it opened: where the files are and what the validation needs.
struct StoreSetup final {
    core::StoreLocations locations;
    platform::UserEnvironment environment;               ///< the user's, for `~` and variables
    std::shared_ptr<const core::Registries> registries;  ///< the handlers the custom items are checked against
};

enum class StoreEventKind : std::uint8_t {
    kOpened,      ///< `setup` is filled
    kOpenFailed,  ///< `message` says why; every later request fails with kFailed
    kLoaded,      ///< `document` is filled
    kSaved,       ///< `message` lists what was written
    kFailed,      ///< a load or a save did not work: `message` says what and why
};

struct StoreEvent final {
    StoreEventKind kind{StoreEventKind::kFailed};
    std::string message;
    StoreSetup setup;
    SettingsDocument document;
};

class SettingsStore final {
public:
    /// Works out the setup. Called once on the worker thread. @return false with a sentence in @p error.
    using Opener = std::function<bool(StoreSetup& setup, std::string& error)>;

    /// Starts the worker, which opens with @p opener and reports kOpened or kOpenFailed.
    explicit SettingsStore(Opener opener);
    ~SettingsStore();
    SettingsStore(const SettingsStore&) = delete;
    SettingsStore& operator=(const SettingsStore&) = delete;
    SettingsStore(SettingsStore&&) = delete;
    SettingsStore& operator=(SettingsStore&&) = delete;

    /// Reads the three files. Answered by kLoaded or kFailed.
    void load();
    /// Writes what @p request says, each file atomically. Answered by kSaved or kFailed.
    void save(SaveRequest request);
    /// @return the events since the last call; never waits.
    [[nodiscard]] std::vector<StoreEvent> poll();

private:
    void enqueue(std::function<void()> job);
    void work();
    void emit(StoreEvent event);
    void run_load();
    void run_save(const SaveRequest& request);

    Opener opener_;
    StoreSetup setup_;  ///< worker only, after opening
    bool opened_{false};

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> jobs_;
    std::vector<StoreEvent> events_;
    bool stopping_{false};
    std::thread worker_;
};

/// Fills @p setup.environment and @p setup.locations for the user running this process, as the engine builds them for
/// that user. @return false with a sentence in @p error when the account has no usable home folder.
[[nodiscard]] bool open_user_locations(StoreSetup& setup, std::string& error);

}  // namespace house::gui

#endif  // HOUSE_GUI_SETTINGS_STORE_HPP
