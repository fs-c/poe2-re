#pragma once

// How much a monster's hit takes off the player (docs/game/monsters.md
// "Damage"): an attack's hit as the game computed its attacker's stats, a
// spell's from its skill's GrantedEffectStatSetsPerLevel row; mitigated by
// the player's stats as the game's own formulas do.

#include "game/stats.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace poe2::game {

// A hit's damage to the player, life and energy shield together.
struct HitDamage {
    bool known = false;
    std::string why;           // when not known
    // A spell's: what its estimate is made of (its row's damage stats, the
    // monster's level scaling), not confirmed yet: `known` stays false, the
    // amounts below are the candidate (logged beside what hits took).
    std::string basis;
    float least = 0.0f;        // the lowest roll, no crit, when it hits
    float expected = 0.0f;     // on average, counting the chance to miss and to crit
    float most = 0.0f;         // the highest roll, a crit
    float hit_chance = 1.0f;   // 0..1
    bool projectile = false;   // it hits when its projectile arrives, after hit_at
};

class DamageModel {
   public:
    // Once: the stat ids, from the player's stats; false (with `why`) when a
    // stat is not in Stats.dat.
    bool load(std::uintptr_t player_stats, std::string* why);
    [[nodiscard]] bool loaded() const { return loaded_; }
    // Each frame: the player's defences.
    void read_player(std::uintptr_t player_stats);
    // The hit of `action` (a monster's action: its skill's stats as the
    // action reads them).
    [[nodiscard]] HitDamage hit(std::uintptr_t action) const;

   private:
    static constexpr int kTypes = 5;  // physical, fire, cold, lightning, chaos
    struct Ids {
        std::array<std::int32_t, kTypes> min{}, max{};
        // A spell's base damage in its row: spell_ (the spell's own hit) and
        // secondary_ (a second hit of the skill).
        std::array<std::int32_t, kTypes> spell_min{}, spell_max{}, second_min{}, second_max{};
        std::int32_t spell_crit_bonus = 0, level = 0, offensiveness = 0, elemental_final = 0;
        std::array<std::int32_t, 3> reference{};  // physical, elemental, chaos
        std::int32_t accuracy = 0, crit_chance = 0, crit_bonus = 0;
        std::int32_t is_attack = 0, is_projectile = 0;
        std::array<std::int32_t, kTypes> resistance{};  // [0] unused
        std::int32_t armour = 0, max_reduction = 0, evasion = 0, max_evade = 0;
    };
    struct Defence {
        std::array<float, kTypes> resistance{};  // fraction
        float armour = 0.0f, max_reduction = 0.0f, evasion = 0.0f, max_evade = 0.0f;
    };
    // One damage type's amount after the player's mitigation.
    [[nodiscard]] float taken(int type, float amount) const;
    [[nodiscard]] HitDamage spell(std::uintptr_t action, std::uintptr_t stats) const;

    bool loaded_ = false;
    StatIds names_;
    Ids ids_;
    Defence defence_;
};

}  // namespace poe2::game
