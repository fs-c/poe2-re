#pragma once

// The overlay's panel built of the game's own controls (game/ui_controls.hpp,
// docs/game/ui.md "Our own controls"): its page from a .ui file the overlay
// serves, opened from an entry in the HUD's menu. Its open state is kept in
// %APPDATA%\poe2-re\native_ui.ini.
//
// Everything here runs on the game's UI thread, inside the host's guard (the
// game's calls may fault or throw).

#include "game/ui_controls.hpp"

#include <cstdint>

namespace poe2::ui::native {

// The panel's .ui files served (game/game_files.hpp). Once, before the UI
// root's first update.
void serve_files();

// In the update of `ui_root`: the panel made when it is not there (a new UI
// root, or the game took it down), and kept up to date.
void update(const game::ui::ControlSites& s, std::uintptr_t ui_root);

// Esc reached the UI root's key handler: the panel closed when it is open
// (true: the key is taken).
bool close_on_escape(const game::ui::ControlSites& s);

// A delegate the panel connected fired (game::ui::connect's id).
void on_event(const game::ui::ControlSites& s, std::uintptr_t id, std::uintptr_t arg);

// The panel's controls out of the game (before the DLL goes): in the update
// of `ui_root`.
void take_down(const game::ui::ControlSites& s, std::uintptr_t ui_root);

}  // namespace poe2::ui::native
