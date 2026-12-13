#pragma once

// Drawing in the world itself (docs/game/rendering.md "In the world"): the
// danger (game/danger.hpp) laid on the ground where the game shows it,
// projected through the game's camera as the game's own world-anchored UI
// is (entity_world_to_ui_pixels), and recorded with the game's UI renderer
// before the in-game state's UI draws (maybe_InGameState::render_ui): in the
// game's frame, under its whole UI (life bars, labels, panels, the map).
//
// "world_view" once, with the camera's and the viewport's sizes; a fault is
// logged ("world_view" ok false) and turns it off.

#include "game/game_map.hpp"
#include "game/ui_pen.hpp"

#include <cstdint>

namespace poe2::game {

class WorldView {
   public:
    // In render_ui's hook, before it (the UIRender task).
    void before_ui(std::uintptr_t in_game_state);

   private:
    bool find_sites();

    const MapSites* sites_ = nullptr;  // the viewport rect and the terrain's height
    const UiSites* ui_ = nullptr;
    bool logged_sites_ = false;
    bool logged_view_ = false;
};

}  // namespace poe2::game
