/// @file engine_menu.hpp
/// @brief The window's Engine menu (docs/ARCHITECTURE.md, 9): this computer, this computer as administrator (pkexec), the
///        servers connected to lately and "Connect to a server..." (ssh), with the dialog that asks for the server.
///        Switching is offered only while nothing is being cleaned.

#ifndef HOUSE_GUI_ENGINE_MENU_HPP
#define HOUSE_GUI_ENGINE_MENU_HPP

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "gui/app_state.hpp"
#include "gui/remote_hosts.hpp"

namespace house::gui {

enum class EngineKind : std::uint8_t {
    kOwn,     ///< in this process, as the window's user
    kRoot,    ///< root's, through pkexec
    kRemote,  ///< on another machine, through ssh
};

/// An engine the window can use.
struct EngineChoice final {
    EngineKind kind{EngineKind::kOwn};
    RemoteHost remote;  ///< for kRemote

    [[nodiscard]] bool operator==(const EngineChoice& other) const {
        return (kind == other.kind) && ((kind != EngineKind::kRemote) || (remote == other.remote));
    }
    [[nodiscard]] bool operator!=(const EngineChoice& other) const {
        return !(*this == other);
    }
};

class EngineMenu final {
public:
    /// @p can_elevate: pkexec and the server are there. @p can_ssh: ssh is there. @p file keeps the servers' list
    /// (null: none is kept).
    EngineMenu(bool can_elevate, bool can_ssh, std::unique_ptr<RecentHostsFile> file);

    /// Once per frame, before drawing: takes the list file's events, and puts a server whose engine said hello
    /// first in the list (only servers that worked are remembered).
    void update(const AppState& state);

    /// Draws the menu inside the main menu bar. @return true with @p next set when the person chose another engine.
    [[nodiscard]] bool draw_menu(const AppState& state, EngineChoice& next);

    /// Draws the connect dialog, outside any menu. @return true with @p next set when the person connects.
    [[nodiscard]] bool draw_dialog(EngineChoice& next);

    /// Opens the connect dialog at the next draw_dialog() (the window's --preview-connect).
    void open_dialog() noexcept {
        open_dialog_ = true;
    }

    /// The window now uses @p choice.
    void using_engine(const EngineChoice& choice);

    [[nodiscard]] const EngineChoice& current() const noexcept {
        return current_;
    }

private:
    bool can_elevate_;
    bool can_ssh_;
    std::unique_ptr<RecentHostsFile> file_;
    std::vector<RemoteHost> recent_;
    std::string file_error_;
    EngineChoice current_;
    bool remembered_{true};  ///< the current engine's server is in the list (or the engine is not a server)
    bool open_dialog_{false};
    std::array<char, kMaxDestination + 1U> destination_{};
    bool administrator_{false};
};

/// @return the line a panel other than the cleaner shows while the engine runs on @p host: such panels read this
///         computer, not the server.
[[nodiscard]] std::string local_panel_note(const RemoteHost& host);

}  // namespace house::gui

#endif  // HOUSE_GUI_ENGINE_MENU_HPP
