#include "game/damage.hpp"

#include "game/memory.hpp"
#include "game/offsets.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <string_view>
#include <vector>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

constexpr std::array<std::string_view, 5> kTypeNames = {"physical", "fire", "cold", "lightning",
                                                        "chaos"};

// The stats an action reads: its skill's set `Action.stat_set` (0 the
// skill's stats, n its n-th additional set; Actions::Action::get_stats; the
// action's override stack is not read).
uintptr_t action_stats(uintptr_t action) {
    const uintptr_t skill = read_ptr(action + o::kActionSkill);
    const auto set = read<std::uint8_t>(action + o::kActionStatSet).value_or(0);
    if (set == 0) {
        return read_ptr(skill + o::kAsiStats);
    }
    const uintptr_t b = read_ptr(skill + o::kAsiStatSets);
    const uintptr_t e = read_ptr(skill + o::kAsiStatSets + 8);
    const uintptr_t at = b + (set - 1) * 16;
    return b != 0 && at < e ? read_ptr(at) : 0;
}

// The GrantedEffectStatSetsPerLevel row of the same set: set 0's, else the
// n-th additional set's.
uintptr_t action_level_row(uintptr_t action) {
    const uintptr_t skill = read_ptr(action + o::kActionSkill);
    const auto set = read<std::uint8_t>(action + o::kActionStatSet).value_or(0);
    if (skill == 0) {
        return 0;
    }
    if (set == 0) {
        return read_ptr(skill + o::kAsiStatSetLevel);
    }
    const uintptr_t b = read_ptr(skill + o::kAsiAdditionalStatSetLevels);
    const uintptr_t e = read_ptr(skill + o::kAsiAdditionalStatSetLevels + 8);
    const uintptr_t at = b + (set - 1) * o::kAsiStatSetLevelEntrySize;
    return b != 0 && at < e ? read_ptr(at) : 0;
}

// A data row's list: {u64 count, items}; empty when unreadable or implausible.
struct List {
    uintptr_t items = 0;
    std::uint64_t count = 0;
};
List list_at(uintptr_t row, std::uint32_t at) {
    const auto count = read<std::uint64_t>(row + at);
    const uintptr_t items = read_ptr(row + at + 8);
    if (!count || *count > 256 || (*count != 0 && items == 0)) {
        return {};
    }
    return {items, *count};
}

}  // namespace

bool DamageModel::load(uintptr_t player_stats, std::string* why) {
    StatIds& stats = names_;
    if (!stats.load(player_stats, why)) {
        return false;
    }
    std::string missing;
    const auto id = [&](const std::string& name) {
        const std::int32_t v = stats.id(name);
        if (v == 0) {
            missing += (missing.empty() ? "" : ", ") + name;
        }
        return v;
    };
    for (int t = 0; t < kTypes; ++t) {
        ids_.min[t] = id(std::format("main_hand_minimum_{}_damage", kTypeNames[t]));
        ids_.max[t] = id(std::format("main_hand_maximum_{}_damage", kTypeNames[t]));
        ids_.spell_min[t] = id(std::format("spell_minimum_base_{}_damage", kTypeNames[t]));
        ids_.spell_max[t] = id(std::format("spell_maximum_base_{}_damage", kTypeNames[t]));
        ids_.second_min[t] = id(std::format("secondary_minimum_base_{}_damage", kTypeNames[t]));
        ids_.second_max[t] = id(std::format("secondary_maximum_base_{}_damage", kTypeNames[t]));
        if (t != 0) {
            ids_.resistance[t] = id(std::format("{}_damage_resistance_%", kTypeNames[t]));
        }
    }
    ids_.spell_crit_bonus = id("spell_critical_hit_damage_bonus");
    ids_.level = id("level");
    ids_.offensiveness = id("monster_base_relative_offensiveness");
    ids_.elemental_final = id("combined_elemental_damage_+%_final");
    ids_.reference = {id("character_sheet_reference_physical_damage"),
                      id("character_sheet_reference_elemental_damage"),
                      id("character_sheet_reference_chaos_damage")};
    ids_.accuracy = id("main_hand_accuracy_rating");
    ids_.crit_chance = id("main_hand_critical_strike_chance");
    ids_.crit_bonus = id("main_hand_critical_hit_damage_bonus");
    ids_.is_attack = id("skill_is_attack");
    ids_.is_projectile = id("is_projectile");
    ids_.armour = id("armour");
    ids_.max_reduction = id("maximum_physical_damage_reduction_%");
    ids_.evasion = id("evasion_rating");
    ids_.max_evade = id("maximum_chance_to_evade_%");
    if (!missing.empty()) {
        *why = "not in Stats.dat: " + missing;
        return false;
    }
    loaded_ = true;
    return true;
}

void DamageModel::read_player(uintptr_t c) {
    for (int t = 1; t < kTypes; ++t) {
        defence_.resistance[t] = static_cast<float>(stat_value(c, ids_.resistance[t])) / 100.0f;
    }
    defence_.armour = static_cast<float>(stat_value(c, ids_.armour));
    defence_.max_reduction = static_cast<float>(stat_value(c, ids_.max_reduction)) / 100.0f;
    defence_.evasion = static_cast<float>(stat_value(c, ids_.evasion));
    defence_.max_evade = static_cast<float>(stat_value(c, ids_.max_evade)) / 100.0f;
}

// Physical: armour's reduction of this hit (the game's armour formula, as
// the estimate_mitigated_* stats compute it): armour / (armour + 10 x the
// hit), at most the player's maximum. The others: the resistance.
float DamageModel::taken(int type, float amount) const {
    if (amount <= 0.0f) {
        return 0.0f;
    }
    if (type == 0) {
        const float a = defence_.armour;
        const float reduction =
            std::min(defence_.max_reduction, a > 0.0f ? a / (a + 10.0f * amount) : 0.0f);
        return amount * (1.0f - reduction);
    }
    return amount * (1.0f - defence_.resistance[type]);
}

namespace {

// A hit's amounts once mitigated (`taken`): the lowest roll without a crit,
// the highest with one, and the average over the chance to hit and to crit.
template <typename Taken>
void fill(HitDamage& out, const std::array<float, 5>& lo, const std::array<float, 5>& hi,
          float chance, float crit, float bonus, Taken taken) {
    const auto sum = [&](float k, bool high, bool avg) {
        float total = 0.0f;
        for (int t = 0; t < 5; ++t) {
            const float amount = avg ? (lo[t] + hi[t]) / 2.0f : (high ? hi[t] : lo[t]);
            total += taken(t, amount * k);
        }
        return total;
    };
    out.hit_chance = chance;
    out.least = sum(1.0f, false, false);
    out.most = sum(bonus, true, false);
    out.expected = chance * ((1.0f - crit) * sum(1.0f, false, true) + crit * sum(bonus, false, true));
}

}  // namespace

HitDamage DamageModel::hit(uintptr_t action) const {
    HitDamage out;
    const uintptr_t c = action_stats(action);
    if (c == 0) {
        out.why = "the action's stats are not read";
        return out;
    }
    const bool projectile = stat_value(c, ids_.is_projectile) != 0;
    if (stat_value(c, ids_.is_attack) == 0) {
        out = spell(action, c);
        out.projectile = projectile;
        return out;
    }
    out.projectile = projectile;
    std::array<float, kTypes> lo{}, hi{};
    float raw = 0.0f;
    for (int t = 0; t < kTypes; ++t) {
        lo[t] = static_cast<float>(stat_value(c, ids_.min[t]));
        hi[t] = static_cast<float>(stat_value(c, ids_.max[t]));
        raw += hi[t];
    }
    if (raw <= 0.0f) {
        out.why = "an attack without damage";
        return out;
    }
    // Chance to hit the player: the game's formula against a player (the
    // calculator of display_main_hand_chance_to_hit_% when
    // display_hit_chance_estimates_against_player is set): 1 - 0.95 evasion
    // / (evasion + 4 accuracy), at least 1 - the maximum chance to evade.
    const float accuracy = static_cast<float>(stat_value(c, ids_.accuracy));
    const float ev = defence_.evasion;
    float chance = ev + accuracy > 0.0f ? 1.0f - 0.95f * ev / (ev + 4.0f * accuracy) : 1.0f;
    chance = std::clamp(chance, 1.0f - defence_.max_evade, 1.0f);
    // Crits: chance in 1/100 %, bonus in %.
    const float crit = std::clamp(static_cast<float>(stat_value(c, ids_.crit_chance)) / 10000.0f,
                                  0.0f, 1.0f);
    const float bonus = 1.0f + static_cast<float>(stat_value(c, ids_.crit_bonus)) / 100.0f;
    out.known = true;
    fill(out, lo, hi, chance, crit, bonus, [&](int t, float a) { return taken(t, a); });
    return out;
}

// A spell: its stat set's per-level row holds its base damage, the float
// stats' values resolved (one per float stat) and the additional stats'
// values. How the server scales them by the monster (its level's reference
// damage, its offensiveness, the elemental "final" from its level) is not
// known yet: the candidate is the row's damage as it stands, and `basis`
// carries those numbers to compare with what hits take.
HitDamage DamageModel::spell(uintptr_t action, uintptr_t c) const {
    HitDamage out;
    const uintptr_t row = action_level_row(action);
    if (row == 0) {
        out.why = "a spell whose GrantedEffectStatSetsPerLevel row is not read";
        return out;
    }
    std::string basis = std::format(
        "level {} actor {:.1f} x{}", read<std::int32_t>(row + o::kStatSetLevelLevel).value_or(-1),
        read<float>(row + o::kStatSetLevelActorLevel).value_or(-1.0f),
        read<std::int32_t>(row + o::kStatSetLevelBaseMultiplier).value_or(-1));
    std::vector<std::pair<std::int32_t, std::int32_t>> stats;
    const List floats = list_at(row, o::kStatSetLevelFloatStats);
    const List resolved = list_at(row, o::kStatSetLevelResolved);
    const List values = list_at(row, o::kStatSetLevelFloatValues);
    const List interpolations = list_at(row, o::kStatSetLevelInterpolations);
    if (resolved.count != floats.count) {
        basis += std::format("; {} float stats, {} resolved", floats.count, resolved.count);
    }
    for (std::uint64_t i = 0; i < floats.count; ++i) {
        const std::int32_t id = names_.id_of_row(read_ptr(floats.items + 16 * i));
        const auto v = i < resolved.count ? read<std::int32_t>(resolved.items + 4 * i) : std::nullopt;
        stats.emplace_back(id, v.value_or(0));
        const std::string name = names_.name(id);
        if (name.find("damage") != std::string::npos) {
            basis += std::format(
                "; {} {:g}->{} ({})", name,
                i < values.count ? read<float>(values.items + 4 * i).value_or(-1.0f) : -1.0f,
                v.value_or(-1),
                i < interpolations.count
                    ? read<std::int32_t>(interpolations.items + 4 * i).value_or(-1)
                    : -1);
        }
    }
    const List more = list_at(row, o::kStatSetLevelAdditionalStats);
    const List more_values = list_at(row, o::kStatSetLevelAdditionalValues);
    for (std::uint64_t i = 0; i < more.count; ++i) {
        const std::int32_t id = names_.id_of_row(read_ptr(more.items + 16 * i));
        const auto v =
            i < more_values.count ? read<std::int32_t>(more_values.items + 4 * i) : std::nullopt;
        stats.emplace_back(id, v.value_or(0));
        const std::string name = names_.name(id);
        if (name.find("damage") != std::string::npos) {
            basis += std::format("; {} {}", name, v.value_or(-1));
        }
    }
    basis += std::format(
        "; monster level {} reference {}/{}/{} offensiveness {} elemental_final {}",
        stat_value(c, ids_.level), stat_value(c, ids_.reference[0]),
        stat_value(c, ids_.reference[1]), stat_value(c, ids_.reference[2]),
        stat_value(c, ids_.offensiveness), stat_value(c, ids_.elemental_final));
    out.basis = std::move(basis);
    // The spell's own hit, else the skill's secondary one.
    const auto amounts = [&](const std::array<std::int32_t, kTypes>& lo_ids,
                             const std::array<std::int32_t, kTypes>& hi_ids,
                             std::array<float, kTypes>& lo, std::array<float, kTypes>& hi) {
        float raw = 0.0f;
        for (const auto& [id, v] : stats) {
            for (int t = 0; t < kTypes; ++t) {
                if (id == lo_ids[t]) {
                    lo[t] = static_cast<float>(v);
                }
                if (id == hi_ids[t]) {
                    hi[t] = static_cast<float>(v);
                    raw += hi[t];
                }
            }
        }
        return raw;
    };
    std::array<float, kTypes> lo{}, hi{};
    if (amounts(ids_.spell_min, ids_.spell_max, lo, hi) <= 0.0f) {
        lo = {};
        hi = {};
        if (amounts(ids_.second_min, ids_.second_max, lo, hi) <= 0.0f) {
            out.why = "a spell without base damage in its row";
            return out;
        }
    }
    out.why = "a spell (its row's damage, the monster's scaling not confirmed)";
    const float crit = std::clamp(
        static_cast<float>(read<std::int32_t>(row + o::kStatSetLevelSpellCrit).value_or(0)) /
            10000.0f,
        0.0f, 1.0f);
    const float bonus = 1.0f + static_cast<float>(stat_value(c, ids_.spell_crit_bonus)) / 100.0f;
    fill(out, lo, hi, 1.0f, crit, bonus, [&](int t, float a) { return taken(t, a); });
    return out;
}

}  // namespace poe2::game
