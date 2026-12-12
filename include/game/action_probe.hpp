#pragma once

// Temporary: what hostile monsters near the player do, logged as they do it,
// to check docs/game/monsters.md against the game ("Check live"). Per frame,
// for each hostile monster within kProbeWithin cells:
//
//   monster_action      a new action (not Move): its type, skill, target,
//                       animation, the animation's events and the game's own
//                       time until contact
//   monster_contact     the animation reached the contact event
//   monster_action_end  the action changed: how long it ran
//   monster_detached    a delayed hit (a GeometryAttack clone) appeared on the
//                       Actor's detached list; monster_detached_end when gone
//   player_damaged      the player's life or energy shield dropped
//   monster_seen        a monster's variety, level, reach, behaviour, rarity,
//                       mods and skills, once when first watched
//   ground_effect       a ground effect appeared within kProbeWithin: its
//                       type, shape, time left, team; ground_effect_end when gone
//
// Every event has `t` (seconds), so a predicted contact can be compared with
// the frame the player was hit.

#include "game/access.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace poe2::game {

inline constexpr float kProbeWithin = 80.0f;  // cells

class ActionProbe {
   public:
    // Once a frame, in an area. `index` is the scene reader's.
    void update(ComponentIndex& index, std::uintptr_t world, std::uintptr_t player);

   private:
    struct Tracked {
        std::uintptr_t entity = 0;
        std::string path;
        std::uintptr_t action = 0;
        std::uint16_t action_id = 0;
        std::uint16_t type = 0;
        std::string skill;
        double started = 0.0;      // s
        float contact_at = -1.0f;  // the track position of the contact event, -1 none
        bool contact_seen = false;
        std::unordered_map<std::uintptr_t, double> detached;  // clone -> since
    };

    void refresh(ComponentIndex& index, std::uintptr_t world, std::uintptr_t player);
    void watch(ComponentIndex& index, std::uint32_t id, Tracked& t, std::uintptr_t player, double now);
    void log_start(ComponentIndex& index, std::uint32_t id, Tracked& t, std::uintptr_t actor,
                   std::uintptr_t player);
    void watch_detached(std::uint32_t id, Tracked& t, std::uintptr_t actor, double now);
    void watch_player(ComponentIndex& index, std::uintptr_t player);
    void log_monster(ComponentIndex& index, std::uint32_t id, std::uintptr_t entity,
                     const std::string& path, int player_team);
    void watch_grounds(ComponentIndex& index,
                       const std::vector<std::pair<std::uint32_t, std::uintptr_t>>& nodes,
                       std::uintptr_t player, int player_team);

    std::uintptr_t world_ = 0;
    std::unordered_map<std::uint32_t, Tracked> tracked_;  // by entity id
    std::unordered_map<std::uint32_t, double> grounds_;   // ground effect id -> since
    double refreshed_at_ = -1e9;
    std::int64_t life_ = -1;
    std::int64_t es_ = -1;
};

}  // namespace poe2::game
