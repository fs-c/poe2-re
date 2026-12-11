#pragma once

// The overlay's ImGui windows. Called on the Present thread under the ImGui
// lock (host/present.cpp), with a frame begun.

#include "game/scene.hpp"

namespace poe2::ui {

// ImGui's ini (window positions, the map's options) in
// %APPDATA%\poe2-re\imgui.ini. Once, after the context is created.
void install_settings();

// Any of the overlay's windows is shown (the window thread asks, under the
// ImGui lock, whether a click may be the overlay's).
[[nodiscard]] bool visible();

// The frame's windows, from what was read of the game this frame. F10 shows
// and hides the panel, F11 the map, Shift+F11 switches the map's layout.
void draw(const game::Scene& scene);

}  // namespace poe2::ui
