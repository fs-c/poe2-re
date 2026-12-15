#pragma once

// What the overlay shows of the game, read once a frame on the Present
// thread (game/access.hpp; docs/game/): the area, the local player and the
// entities the game's map gets marks for (game/game_map.hpp). Also logs, as it
// reads: an "area" event on each area change, an "action" event each time
// the player's action changes (what it does, as it does it). Also what is
// dangerous near the player: hostile monsters' attacks under way and hostile
// ground effects (docs/game/monsters.md).

#include "game/access.hpp"
#include "game/damage.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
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

// An attack's shape: a melee swing's damage pattern (docs/game/monsters.md
// "Melee") or a delayed geometry hit's (circle, cone, rectangle): sizes in
// world units, angles in radians (a cone's or a sector's whole width; a
// circle of angle 0 is whole), laid out from the attack's (x, y) towards
// where it aims.
enum class PatternShape : std::uint8_t { Cone, Rectangle, Circle, Hourglass, Crescent };
struct Pattern {
    PatternShape shape = PatternShape::Cone;
    float width = 0.0f;
    float length = 0.0f;
    float angle = 0.0f;
};

// A hostile monster's attack under way, before it hits or while it does
// (docs/game/monsters.md): its current action, timed by its animation's
// contact event, for a melee swing by its first damage pattern's window, or
// for a wind-up by its next event with scripted handlers ("Scripted
// events"); or a delayed geometry hit on its detached list, timed by the clone's
// countdowns ("Geometry attacks").
struct Attack {
    std::uint32_t id = 0;   // the monster's
    float x = 0.0f;         // grid: the monster, or where a delayed hit stands
    float y = 0.0f;
    float aim_x = 0.0f;     // its target entity or cell, or a cell along a hit's direction
    float aim_y = 0.0f;
    double hit_at = 0.0;    // scene_clock() when it (first) hits
    double hits_until = 0.0;  // scene_clock() until when it hits (a sweep); hit_at for one hit
    float wind_up = 0.0f;   // seconds from its start to hit_at; 0 when not seen start
    bool shaped = false;    // `pattern` holds
    Pattern pattern;
    std::string skill;      // its granted effect's id
    HitDamage damage;       // what its hit takes off the player
    std::uintptr_t source = 0;  // its action (the cast, or the delayed clone)
    // scene_clock() until when it shows: it fades out over kAttackFade after
    // it hits, or after it was last read when it went before its hit.
    double shown_until = 0.0;
};

// How long an attack fades out once past its hit or no longer read: a cast
// gone at contact, its delayed clone a moment later, an attack read and not
// for a frame show as one, not as a blink.
inline constexpr double kAttackFade = 0.3;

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

// A hostile projectile in flight (docs/game/monsters.md "Projectiles"): where
// it is and how it moves, from its positions frame to frame.
struct Projectile {
    std::uint32_t id = 0;
    float x = 0.0f;  // grid
    float y = 0.0f;
    float vx = 0.0f;  // grid per second
    float vy = 0.0f;
    float radius = 0.0f;  // grid: Positioned's object size
};

// One of the player's pools (docs/game/character.md "Life"): its current
// value out of its max less what is reserved (VitalPool::get_unreserved_max).
struct Pool {
    int current = 0;
    int max = 0;  // unreserved
    [[nodiscard]] float fraction() const {
        return max > 0 ? static_cast<float>(current) / static_cast<float>(max) : 0.0f;
    }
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

    // Read every frame.
    Pool life;
    Pool mana;
    Pool es;
    bool paused = false;  // the world's tick stands still (ClientGameWorld.paused: the Esc menu)

    // Read a few times a second: those the game holds now and those
    // remembered.
    std::vector<Mark> marks;
    // Read a few times a second: those the game holds now.
    std::vector<GroundEffect> grounds;
    // Read every frame, of the hostile monsters within kAttacksWithin.
    std::vector<Attack> attacks;
    // Read every frame: those moving.
    std::vector<Projectile> projectiles;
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
    // What reading a monster's attack found: drawn, nothing to draw (no
    // attack, or past its hit), or why an attack under way is not drawn.
    enum class AttackRead : std::uint8_t { Drawn, Idle, Past, NoAnimation, NoContact, NoSwing };
    void read_attacks();
    // The hostile projectiles in the active entity map, and how each moved
    // since the game last moved it.
    void read_projectiles(std::uintptr_t world, int player_team, double now);
    struct Flight {
        float x = 0.0f;  // grid, when it last moved
        float y = 0.0f;
        double at = 0.0;
        float vx = 0.0f;
        float vy = 0.0f;
        int moves = 0;  // times seen moving
        bool seen = false;  // this frame
    };
    AttackRead read_attack(std::uintptr_t entity, float distance, Attack* out);
    // An "attack_skipped" event, once an area per monster type, action and
    // reason: an attack under way the danger does not show.
    void log_skipped(std::uintptr_t entity, std::uintptr_t action, const char* why, float distance);
    // A "scripted_events" event, once an area per monster type and skill: an
    // action timed by its scripted events, its animation's named events and
    // which run handlers (`named` by time, `handled` beside it).
    void log_scripted(std::uintptr_t entity, std::uintptr_t action,
                      const std::vector<std::pair<float, std::string>>& named,
                      const std::vector<bool>& handled, float distance);
    // A monster's detached actions: its delayed geometry hits as attacks,
    // the rest logged as "attack_skipped".
    void read_detached(std::uintptr_t entity, std::uint32_t id, float distance, double now);
    // A geometry action's (GeometryAttack / GeometrySpell, cast or a
    // delayed clone) shape as its hit takes it: the game's getters, called
    // once an action; and a clone's wait as first seen.
    struct Geometry {
        std::uint16_t type = 0;       // the action's type key and id, as read then
        std::uint16_t action_id = 0;
        bool shaped = false;  // a shape the danger draws
        Pattern pattern;
        float wait = -1.0f;  // a clone's, as first seen
        std::string skill;   // its granted effect's id
        bool seen = false;   // this frame
    };
    Geometry& geometry(std::uintptr_t entity, std::uintptr_t action, float distance);
    // A geometry action being cast: where its shape will stand and point, as
    // GetTargetData will place it at contact (`contact`: the animation's
    // "contact" event, 0 when none); false (logged) when the row's kinds of
    // point are not ones read.
    bool place_geometry(std::uintptr_t entity, std::uintptr_t action, std::uintptr_t contact,
                        float distance, Attack* a);
    // The player's defences for the damage estimate (loading its stat ids
    // the first time); each attack that could reach the player as a
    // "hit_taken" event with what its window lost (docs/game/monsters.md
    // "Damage").
    void read_damage(std::uintptr_t player, double now);
    // The attacks read no longer, kept while they fade (kAttackFade), unless
    // a newer attack of the same monster and skill took over.
    void hold_attacks(double now);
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
    std::unordered_set<std::string> logged_skips_;  // attack_skipped's keys, this area
    std::unordered_map<std::uintptr_t, Geometry> geometry_;  // by the action, while it is read
    std::unordered_map<std::uint32_t, Flight> flights_;  // by the projectile's id, while it is held
    DamageModel damage_;
    bool damage_tried_ = false;
    int last_pool_ = -1;  // the player's life + energy shield, last frame
    struct Held {
        Attack attack;            // as last read
        double first_seen = 0.0;
        double last_seen = 0.0;
    };
    std::unordered_map<std::uintptr_t, Held> held_;  // by the attack's source
    // Attacks that could reach the player, until a moment after their hit
    // (their projectile's flight for a projectile): the player's life and
    // energy shield lost meanwhile; by monster and skill, its hits whose
    // windows overlap taken together.
    struct Landing {
        Attack attack;
        double until = 0.0;  // when its window closes
        int lost = 0;        // in its window
        int others = 0;      // most other windows open at once
        std::unordered_set<std::uintptr_t> hits;  // its attacks' sources
    };
    std::unordered_map<std::string, Landing> landing_;
};

}  // namespace poe2::game
