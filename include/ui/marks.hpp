#pragma once

// How the map draws each kind of mark: shown or not, its icon, colour, size
// and label. A kind is a monster's by rarity ("monster", "magic monster",
// "rare monster", "unique monster", each also "... asleep"), "player", a
// MinimapIcons Id (exits and POIs), a chest's metadata name by rarity
// ("EzomyteChest_05", "magic EzomyteChest_05", ...) or an interactable's
// metadata name (both without an icon). It takes its defaults the first time
// it is seen, then keeps what the map's marks view sets, in ImGui's ini.
// Present thread, under the ImGui lock.

#include "game/scene.hpp"
#include "imgui.h"

#include <string>
#include <span>
#include <string_view>
#include <vector>

namespace poe2::ui {

// Saved by index in the ini: new shapes go at the end.
enum class Shape : int { Dot, Ring, RingDot, Square, Diamond, Triangle, Cross, Plus, Star, Chest, Person,
                        Speech, Skull };

struct MarkStyle {
    bool show = true;
    Shape shape = Shape::Dot;
    int rgb = 0xEBEBEB;
    float size = 1.0f;  // times the look's mark size
    bool label = false;
    std::string text;  // the label; the kind's name when empty
};

// The style of m's kind, made on first sight; the label to draw in *label.
MarkStyle& mark_style(const game::Mark& m, std::string_view* label);

// A shape about p of radius r; grow > 0 widens it by that many pixels on
// every side (its halo).
void draw_shape(ImDrawList* dl, Shape shape, ImVec2 p, float r, float grow, ImU32 color);
// How far right of its centre a shape of radius r reaches.
float shape_extent(Shape shape, float r);

// The styles in ImGui's ini; once, before the first frame.
void marks_install_settings();

// Appends each kind's colour to *out.
void marks_colors(std::vector<int>* out);

// The map tab's marks view: every kind seen, those in the area first; the
// colour pickers offer `in_use`.
void marks_options(const game::Scene& scene, std::span<const int> in_use);

}  // namespace poe2::ui
