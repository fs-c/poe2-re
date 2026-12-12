#pragma once

// The area map (after poe-re's): the walk grid's walls and ground, the
// player, monsters, exits and the minimap's POIs, as a window or as an overlay
// over the whole screen, drawn as the game draws the ground about the player.
// Click-through unless Ctrl is held: then drag pans, the wheel zooms,
// double-click follows the player again. F11 shows it, Shift+F11 switches the
// layout (ui/panel.cpp). Present thread, under the ImGui lock.

#include "game/scene.hpp"

namespace poe2::ui {

// The map's options in ImGui's ini; once, before the first frame.
void map_install_settings();

[[nodiscard]] bool map_shown();
void map_toggle();
void map_switch_layout();

// The panel's map tab: show, layout, follow; then a look view (the current
// layout's look and contrast) and a marks view (ui/marks.hpp).
void map_options(const game::Scene& scene);

void draw_map(const game::Scene& scene);

}  // namespace poe2::ui
