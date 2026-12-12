#pragma once

// What the overlay shows of the game, read once a frame on the Present
// thread (game/access.hpp; docs/game/): the area, the local player, the
// camera, the walk grid, and the entities a map marks. Also logs, as it
// reads: an "area" event on each area change, an "action" event each time
// the player's action changes (what it does, as it does it).

#include "game/access.hpp"
#include "game/strongbox_probe.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace poe2::game {

// The walk grid of an area (docs/game/world.md): a nibble per cell, 0 where
// nothing walks, else the class of the cell's distance from walls.
struct WalkGrid {
    int width = 0;   // cells: tiles * 23
    int height = 0;
    int bytes_per_row = 0;
    std::vector<std::uint8_t> packed;  // two cells a byte, the even x in the low nibble

    [[nodiscard]] std::uint8_t nibble(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return 0;
        }
        const std::uint8_t b =
            packed[static_cast<std::size_t>(y) * static_cast<std::size_t>(bytes_per_row) +
                   static_cast<std::size_t>(x / 2)];
        return x % 2 == 0 ? (b & 0xF) : (b >> 4);
    }
};

// The game's camera: world to its viewport's pixels (docs/game/world.md).
struct CameraView {
    std::array<float, 16> world_to_clip{};  // row vectors
    float width = 0.0f;
    float height = 0.0f;

    // World (x, y, z) to pixels of a display `dw` x `dh`. False behind the
    // camera.
    bool project(float x, float y, float z, float dw, float dh, float* sx, float* sy) const;
};

enum class MarkKind : std::uint8_t {
    Monster,      // hostile and alive
    Exit,         // a MinimapIcon on an AreaTransition
    Poi,          // any other MinimapIcon
    OtherPlayer,  // a player that is not ours
    // Without a MinimapIcon (docs/game/entities.md "Chest", "Targetable"):
    Chest,         // a Chest not opened, opened by a click
    Breakable,     // a Chest not opened, opened by damage (barrels, pots)
    Interactable,  // anything else targetable with an InteractionAction
};

// A monster's or a chest's rarity, ObjectMagicProperties' (docs/game/entities.md).
// Bosses are unique.
enum class Rarity : std::uint8_t { Normal, Magic, Rare, Unique };

// An entity the map marks, at its grid position. The game holds only what
// is near the player, so the reader remembers each mark when it is no longer
// held: where it was last seen.
struct Mark {
    MarkKind kind = MarkKind::Poi;
    float x = 0.0f;  // grid
    float y = 0.0f;
    bool active = true;  // in the active entity map (awake), else the other
    Rarity rarity = Rarity::Normal;  // a monster's or a chest's
    // A POI's or an exit's MinimapIcons Id; else the name in the entity's
    // metadata path (a chest's, a breakable's, an interactable's).
    std::string name;
    std::uint32_t id = 0;  // the entity's, in the entity maps
    bool moves = false;    // a monster or a player: where it was last seen is a guess
    float unseen_s = 0.0f;  // seconds since the game last held it; 0 while it does
};

// How long a mark that moves is remembered once the game no longer holds it.
inline constexpr float kLastSeenFor = 60.0f;

// What the minimap has revealed (docs/game/world.md "Minimap"): a value a
// tile, 0 unexplored to 1 explored, fading out at the edge of what the player
// came near.
struct Explored {
    bool all = false;  // the whole area is revealed (towns)
    int width = 0;     // tiles, as the walk grid's
    int height = 0;
    std::vector<float> value;  // x + width * y

    // At grid cell (gx, gy), between the tiles' centres.
    [[nodiscard]] float at(float gx, float gy) const;
    bool operator==(const Explored&) const = default;
};

struct Scene {
    // Readable and in an area: everything below holds.
    bool ok = false;
    std::string why;  // when not ok

    std::uintptr_t world = 0;  // changes with the area
    std::string area_id;       // WorldAreas Id ("G1_2")
    std::string area_name;     // ("Clearfell")

    float player_x = 0.0f;  // grid (world / (250/23))
    float player_y = 0.0f;
    float player_z = 0.0f;  // world, Render+0x1B0
    CameraView camera;
    // What of the game's covers the view ("" when nothing does): a map would
    // be in its way (Reader::read_cover).
    std::string cover;

    // Read only while wanted (Reader::update): the walk grid and what is
    // explored (each a new object when it changed; explored is null when the
    // game's could not be read), and the marks: those held now and those
    // remembered.
    std::shared_ptr<const WalkGrid> walk;
    std::shared_ptr<const Explored> explored;
    std::vector<Mark> marks;
};

// Reads the scene; keeps what is read less often (the walk grid, the marks)
// and what it compares against (the area, the player's action).
class Reader {
   public:
    // Once a frame. With `want_map`, the walk grid (on an area change and
    // every couple of seconds) and the marks (a few times a second) too.
    const Scene& update(bool want_map);
    [[nodiscard]] const Scene& scene() const { return scene_; }

   private:
    const Scene& read_scene(bool want_map);
    void read_walk(std::uintptr_t world);
    void read_explored(std::uintptr_t in_game, std::uintptr_t world);
    void read_marks(std::uintptr_t world, std::uintptr_t player);
    void log_marks_left();
    void log_action(std::uintptr_t player);
    // Scene::cover (docs/game/ui.md "What covers the view"); false when the
    // UI root is not as expected.
    bool read_cover(const Roots& r);

    // A mark and when the game last held it.
    struct Known {
        Mark mark;
        double seen_at = 0.0;  // seconds
        bool held = true;      // at the last read
    };

    Scene scene_;
    ComponentIndex index_;
    StrongboxProbe strongboxes_;
    std::unordered_map<std::uint32_t, Known> known_;  // by entity id, this area's
    // How far from the player marks were when the game stopped holding them
    // (alive), this area: how far it holds them (logged on leaving the area).
    std::vector<float> left_at_;
    std::string explored_why_;  // logged once an area when it cannot be read
    double walk_at_ = -1e9;   // seconds, when last read
    double marks_at_ = -1e9;
    std::uintptr_t last_action_ = 0;
    std::uint16_t last_skill_ = 0;
    std::string logged_why_;  // the last "scene" event's
    bool logged_no_rarity_ = false;  // in this area
    std::string logged_cover_;       // the last "cover" event's
};

}  // namespace poe2::game
