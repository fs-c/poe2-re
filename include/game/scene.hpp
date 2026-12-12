#pragma once

// What the overlay shows of the game, read once a frame on the Present
// thread (game/access.hpp; docs/game/): the area, the local player and the
// entities the game's map gets marks for (game/game_map.hpp). Also logs, as it
// reads: an "area" event on each area change, an "action" event each time
// the player's action changes (what it does, as it does it). Also what is
// dangerous near the player: hostile monsters' attacks under way and hostile
// ground effects (docs/game/monsters.md).

#include "game/access.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace poe2::game {

enum class MarkKind : std::uint8_t {
    Icon,       // with a MinimapIcon the game shows (exits, waypoints, NPCs, ...)
    Strongbox,  // its icon while the game shows it, and its encounter's state
    Monster,  // hostile and alive
    // Without a MinimapIcon (docs/game/entities.md "Chest", "Targetable"):
    Chest,         // a Chest not opened
    Interactable,  // anything else targetable with an InteractionAction
};

// A monster's or a chest's rarity, ObjectMagicProperties' (docs/game/entities.md).
// Bosses are unique.
enum class Rarity : std::uint8_t { Normal, Magic, Rare, Unique };

// A strongbox's encounter, from its Chest (docs/game/entities.md
// "Strongboxes"): not yet clicked, its daemons alive, they are dead (the box
// opened; the game hides its icon).
enum class Encounter : std::uint8_t { Ready, Running, Done };

// An entity the map marks, at its grid position. The game holds only what
// is near the player, so the reader remembers each mark when it is no longer
// held: where it was last seen.
struct Mark {
    MarkKind kind = MarkKind::Icon;
    float x = 0.0f;  // grid
    float y = 0.0f;
    bool active = true;  // in the active entity map (awake), else the other
    Rarity rarity = Rarity::Normal;  // a monster's or a chest's
    std::string name;  // an icon's or a strongbox's MinimapIcons Id
    bool icon_hidden = false;  // a strongbox's icon, hidden by the game
    Encounter encounter = Encounter::Ready;  // a strongbox's
    std::uint32_t id = 0;  // the entity's, in the entity maps
    bool moves = false;    // a monster: where it was last seen is a guess
    float reach = 0.0f;    // a monster's: its maximum attack distance plus its size, cells
    float unseen_s = 0.0f;  // seconds since the game last held it; 0 while it does
};

// How long a mark that moves is remembered once the game no longer holds it.
inline constexpr float kLastSeenFor = 60.0f;

// The scene's clock (seconds, steady): when an attack hits or a ground
// effect ends, to be compared with it.
[[nodiscard]] double scene_clock();

// A melee swing's damage pattern (docs/game/monsters.md "Melee"): sizes in
// world units, angles in radians, laid out from the monster towards where it
// aims.
enum class PatternShape : std::uint8_t { Cone, Rectangle, Circle, Hourglass, Crescent };
struct Pattern {
    PatternShape shape = PatternShape::Cone;
    float width = 0.0f;
    float length = 0.0f;
    float angle = 0.0f;
};

// A hostile monster's attack under way, before it hits (docs/game/monsters.md
// "When: time until contact"): its animation's contact event, or for a melee
// swing its first damage pattern's window.
struct Attack {
    std::uint32_t id = 0;   // the monster's
    float x = 0.0f;         // the monster, grid
    float y = 0.0f;
    float aim_x = 0.0f;     // its target entity, or the cell it targets
    float aim_y = 0.0f;
    double hit_at = 0.0;    // scene_clock() when it hits
    float wind_up = 0.0f;   // seconds from the animation's start to the hit
    bool melee = false;     // `pattern` holds
    Pattern pattern;
};

// A hostile ground effect (docs/game/monsters.md "Ground effects"): a circle,
// or a ring when `inner` is set, of grid cells.
enum class Ground : std::uint8_t { Cold, Fire, Chaos, Lightning, Other };
struct GroundEffect {
    float x = 0.0f;  // grid
    float y = 0.0f;
    float radius = 0.0f;
    float inner = 0.0f;
    Ground kind = Ground::Other;
    double ends_at = 0.0;  // scene_clock(); infinity when it does not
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

    // Read a few times a second: those the game holds now and those
    // remembered.
    std::vector<Mark> marks;
    // Read a few times a second: those the game holds now.
    std::vector<GroundEffect> grounds;
    // Read every frame, of the hostile monsters within kAttacksWithin.
    std::vector<Attack> attacks;
};

// Attacks are read of the monsters this near the player (cells).
inline constexpr float kAttacksWithin = 120.0f;

// Reads the scene; keeps what is read less often (the marks) and what it
// compares against (the area, the player's action).
class Reader {
   public:
    // Once a frame; the marks a few times a second.
    const Scene& update();
    [[nodiscard]] const Scene& scene() const { return scene_; }

   private:
    const Scene& read_scene();
    void read_marks(std::uintptr_t world, std::uintptr_t player);
    void read_ground(std::uintptr_t entity, std::uintptr_t ground, int player_team, double now);
    void read_attacks();
    bool read_attack(std::uintptr_t entity, Attack* out);
    bool read_rarity(std::uintptr_t entity, bool needed, Rarity* out);
    void log_marks_left();
    void log_action(std::uintptr_t player);

    // A mark and when the game last held it.
    struct Known {
        Mark mark;
        std::uintptr_t entity = 0;  // while held
        double seen_at = 0.0;  // seconds
        bool held = true;      // at the last read
    };

    Scene scene_;
    ComponentIndex index_;
    std::unordered_map<std::uint32_t, Known> known_;  // by entity id, this area's
    // How far from the player marks were when the game stopped holding them
    // (alive), this area: how far it holds them (logged on leaving the area).
    std::vector<float> left_at_;
    double marks_at_ = -1e9;  // seconds, when last read
    std::uintptr_t last_action_ = 0;
    std::uint16_t last_type_ = 0;  // the action type key
    std::string logged_why_;  // the last "scene" event's
    bool logged_no_rarity_ = false;  // in this area
    std::string logged_grounds_;  // ground effects' shapes and kinds logged, this area
};

}  // namespace poe2::game
