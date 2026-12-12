#pragma once

// The game's own map, with more on it (docs/game/rendering.md "Our marks on
// the game's map"):
//
// - The floor: after the game applies its reveals
//   (minimap_visibility_flush_reveals), one more of the game's reveal draws
//   into the GPU visibility texture only, centred kFloorDistance radii off
//   the map so that it is ~kFloor over all of it: what is unexplored shows at
//   saturate(kFloor * 2) opacity, the CPU grid stays as the game keeps it.
//   Skipped while a reset, a full or a bounded reveal is pending (it would
//   apply it). "game_map_floor" once.
// - Icons ahead of time: after either map's MapView draws (vslot 47), the
//   game's own icon of every entity with a MinimapIcon the game does not
//   hide that the scene knows of (exits, waypoints, NPCs, strongboxes, ...)
//   is in its icon vector, shown over the unexplored too: appended, or the
//   game's own entry made to show there.
// - Marks: then, on the large map, the interactables without an icon, the
//   chests not opened by rarity, the strongboxes whose encounter runs (a
//   pulsing ring around the icon) or is done (a greyed box) and the
//   monsters by rarity, drawn with the game's UI renderer where the map
//   shows their world position (the projection of its labels, at the
//   terrain's height there).
// - Danger, on the large map, each shown as the options say: hostile ground
//   effects (a circle or a ring of their kind's colour, fading out over their
//   last second), hostile monsters' attacks under way (a melee swing's
//   damage pattern laid out towards its aim, filling up until it hits; any
//   other attack a line to where it aims and a marker filling up until it
//   hits), and the monsters' reach (a faint ring).
// - Zoom: each map's zoom (MapView+0x394, read by its GPU draw when the
//   command list runs) is the game's times a factor of ours, set before the
//   map draws; Ctrl+wheel changes the factor of the map last drawn. The
//   game's zooms are put back on unload.
//
// The scene's marks are handed over from the Present thread. A fault in it
// is logged ("game_map" ok false) and turns it off.

#include "game/scene.hpp"
#include "game/ui_pen.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace poe2::game {

struct MapSites {
    std::uintptr_t flush_reveals = 0;
    std::uintptr_t render_reveal = 0;
    std::uintptr_t viewport_rect = 0;  // g_ui_viewport_rect
    std::uintptr_t map_view_draw = 0;  // MapView vslot 47
    std::uintptr_t absolute_position = 0;
    std::uintptr_t ui_rect_to_screen = 0;
    std::uintptr_t minimap_icons_get = 0;  // dat_get_MinimapIcons_loaded
    std::uintptr_t icons_grow = 0;         // the icon vector's _Emplace_reallocate
    std::uintptr_t height_at_world = 0;    // Terrain::TileMap::get_height_at_world
};
// Found once (patterns, MapView's vtable when the game is the offsets'
// build); null with `why` when one is not.
[[nodiscard]] const MapSites* map_sites(std::string* why);

// What the large map shows of the danger (the panel's "map" tab sets them).
struct MapOptions {
    std::atomic<bool> attacks{true};
    std::atomic<bool> grounds{true};
    std::atomic<bool> reach{false};
};
[[nodiscard]] MapOptions& map_options();

// From the Present thread, once a frame: the marks to show from now on.
void publish_map_marks(const Scene& scene);

// From the window thread: Ctrl+wheel by `delta` (WHEEL_DELTA a notch). False
// when no map was drawn just now (the wheel is the game's).
bool map_zoom_wheel(int delta);

class GameMap {
   public:
    // In the game's flush hook, after it (its render-prep context).
    void after_flush(std::uintptr_t minimap, std::uintptr_t context);
    // In MapView::draw's hook, before it and after it (the UIRender task).
    void before_draw(std::uintptr_t map_view);
    void after_draw(std::uintptr_t map_view);
    // Once no thread is in the hooks: the maps' zooms back as the game set them.
    void unload();

   private:
    // A map's zoom: the game's, and what we last set.
    struct Zoom {
        std::uintptr_t view = 0;
        float game = 0.0f;
        float set = 0.0f;
    };
    bool find_sites();
    // The MinimapIcons table: each Id's row index and row; false (logged
    // once) when it is not as expected.
    bool read_icon_table();

    const MapSites* sites_ = nullptr;
    const UiSites* ui_ = nullptr;
    bool logged_sites_ = false;
    std::atomic<bool> logged_floor_{false};
    Zoom zoom_[2];  // the large map's, the corner's
    std::uintptr_t icon_rows_ = 0;  // the table's first row, when read
    bool icon_table_bad_ = false;
    struct Row {
        std::uint32_t index;
        std::uintptr_t row;
    };
    std::unordered_map<std::string, Row> icon_ids_;
    std::string logged_missing_;  // the Ids without a row, logged so far
};

}  // namespace poe2::game
