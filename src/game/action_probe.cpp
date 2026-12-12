#include "game/action_probe.hpp"

#include "base/event_log.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"

#include <chrono>
#include <cmath>
#include <format>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

constexpr double kRefreshEvery = 0.25;  // s
constexpr std::size_t kMaxEvents = 64;  // of one animation

double now_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// An MSVC std::string (16 bytes inline while its capacity is under 16, else
// a pointer; size at +0x10, capacity at +0x18).
std::string read_string(uintptr_t at) {
    const auto size = read<std::uint64_t>(at + 0x10);
    const auto cap = read<std::uint64_t>(at + 0x18);
    if (!size || !cap || *size > 256) {
        return "?";
    }
    return read_cstr(*cap < 16 ? at : read_ptr(at), *size + 1).value_or("?");
}

struct Grid {
    std::int32_t x = 0;
    std::int32_t y = 0;
};

Grid read_grid(uintptr_t at) {
    return {read<std::int32_t>(at).value_or(0), read<std::int32_t>(at + 4).value_or(0)};
}

Grid entity_grid(uintptr_t entity) {
    return read_grid(read_ptr(entity + o::kObjectPositioned) + o::kPositionedGrid);
}

std::string grid_json(Grid g) { return std::format("[{},{}]", g.x, g.y); }

// The melee damage patterns of animation `index` in the controller `meta`, as
// JSON: [{shape, from, to, width, length, angle, detached}] (key frames' first
// and last x), or null without an entry.
std::string melee_patterns(uintptr_t meta, std::int32_t index, float& first_from) {
    const uintptr_t b = read_ptr(meta + o::kMetaMelee);
    const uintptr_t en = read_ptr(meta + o::kMetaMelee + 8);
    if (b == 0 || en < b || (en - b) / o::kMeleeEntrySize > 4096) {
        return std::format("{{\"bad\":\"0x{:x}..0x{:x}\"}}", b, en);
    }
    for (uintptr_t p = b; p < en; p += o::kMeleeEntrySize) {
        if (read<std::int32_t>(p).value_or(-1) != index) {
            continue;
        }
        const uintptr_t pb = read_ptr(p + o::kMeleePatterns);
        const uintptr_t pe = read_ptr(p + o::kMeleePatterns + 8);
        std::string out = "[";
        for (uintptr_t d = pb; d != 0 && d < pe && (d - pb) / o::kDamagePatternSize < 16;
             d += o::kDamagePatternSize) {
            const uintptr_t kb = read_ptr(d + o::kPatternKeyFrames);
            const uintptr_t ke = read_ptr(d + o::kPatternKeyFrames + 8);
            const float from = kb != 0 && ke > kb ? read<float>(kb).value_or(-1.0f) : -1.0f;
            const float to = kb != 0 && ke > kb ? read<float>(ke - 8).value_or(-1.0f) : -1.0f;
            if (first_from < 0.0f || (from >= 0.0f && from < first_from)) {
                first_from = from;
            }
            out += std::format(
                "{}{{\"shape\":{},\"keys\":{},\"from\":{:.3f},\"to\":{:.3f},\"width\":{:.2f},"
                "\"length\":{:.2f},\"angle\":{:.2f},\"detached\":{}}}",
                out.size() > 1 ? "," : "", read<std::uint32_t>(d + o::kPatternShape).value_or(99),
                kb != 0 && ke > kb ? (ke - kb) / 8 : 0, from, to,
                read<float>(d + o::kPatternWidth).value_or(-1.0f),
                read<float>(d + o::kPatternLength).value_or(-1.0f),
                read<float>(d + o::kPatternAngle).value_or(-1.0f),
                read<std::uint8_t>(d + o::kPatternDetached).value_or(0));
        }
        return out + "]";
    }
    return std::format("{{\"none_of\":{}}}", (en - b) / o::kMeleeEntrySize);
}

// The GrantedEffects row of an action's skill.
uintptr_t granted_effect_of(uintptr_t action) {
    const uintptr_t asi = read_ptr(action + o::kActionSkill);
    return read_ptr(read_ptr(asi + o::kAsiGrantedEffectPerLevel));
}

// Its Id.
std::string skill_of(uintptr_t action) {
    return read_wcstr(read_ptr(granted_effect_of(action)), 128).value_or("?");
}

// The Ids of a dat list of handles ({u64 n, 16-byte {Row*, Resource*}...}),
// as a JSON array.
std::string handle_ids(uintptr_t list) {
    const auto n = read<std::uint64_t>(list).value_or(0);
    const uintptr_t items = read_ptr(list + 8);
    std::string out = "[";
    for (std::uint64_t i = 0; items != 0 && i < n && i < 64; ++i) {
        std::string id;
        json_string(id, read_wcstr(read_ptr(read_ptr(items + 16 * i)), 128).value_or("?"));
        out += (out.size() > 1 ? "," : "") + id;
    }
    return out + "]";
}

// The Mods Ids of an ObjectMagicProperties mod vector at `vec`.
std::string mod_ids(uintptr_t vec) {
    const uintptr_t b = read_ptr(vec);
    const uintptr_t e = read_ptr(vec + 8);
    std::string out = "[";
    for (uintptr_t m = b; b != 0 && m < e && (m - b) / o::kOmpModSize < 64; m += o::kOmpModSize) {
        std::string id;
        json_string(id, read_wcstr(read_ptr(read_ptr(m + o::kOmpModRow)), 128).value_or("?"));
        out += (out.size() > 1 ? "," : "") + id;
    }
    return out + "]";
}

}  // namespace

void ActionProbe::update(ComponentIndex& index, uintptr_t world, uintptr_t player) {
    if (world != world_) {
        world_ = world;
        tracked_.clear();
        grounds_.clear();
        refreshed_at_ = -1e9;
        life_ = es_ = -1;
    }
    const double now = now_s();
    if (now - refreshed_at_ >= kRefreshEvery) {
        refreshed_at_ = now;
        refresh(index, world, player);
    }
    for (auto it = tracked_.begin(); it != tracked_.end();) {
        // Still the entity it was (not freed and reused).
        if (read<std::uint32_t>(it->second.entity + 0x88).value_or(0) != it->first) {
            it = tracked_.erase(it);
            continue;
        }
        watch(index, it->first, it->second, player, now);
        ++it;
    }
    watch_player(index, player);
}

// Which monsters to watch: hostile, alive, within kProbeWithin (the active
// entity map).
void ActionProbe::refresh(ComponentIndex& index, uintptr_t world, uintptr_t player) {
    const auto team_of = [](uintptr_t entity) {
        return read<std::uint16_t>(read_ptr(entity + o::kObjectPositioned) + o::kPositionedTeam)
                   .value_or(0) &
               0x7FFF;
    };
    const int player_team = team_of(player);
    const Grid p = entity_grid(player);
    std::vector<std::pair<std::uint32_t, uintptr_t>> nodes;
    if (!map_values(world + o::kWorldEntityManager + o::kEntityMapA, 100000, &nodes)) {
        return;
    }
    std::unordered_set<std::uint32_t> near;
    for (const auto& [id, entity] : nodes) {
        if (entity == player || index.find(entity, "Monster") == 0 || team_of(entity) == player_team) {
            continue;
        }
        const auto life =
            read<std::int32_t>(index.find(entity, "Life") + o::kLifeLife + o::kPoolCurrent);
        const Grid g = entity_grid(entity);
        if (!life || *life <= 0 || std::hypot(float(g.x - p.x), float(g.y - p.y)) > kProbeWithin) {
            continue;
        }
        near.insert(id);
        auto [it, added] = tracked_.try_emplace(id);
        if (added) {
            it->second.entity = entity;
            it->second.path = object_path(entity);
            log_monster(index, id, entity, it->second.path, player_team);
        }
    }
    std::erase_if(tracked_, [&](const auto& kv) { return !near.contains(kv.first); });
    watch_grounds(index, nodes, player, player_team);
}

// What a monster is (monsters.md "The monster itself"), once when first seen.
void ActionProbe::log_monster(ComponentIndex& index, std::uint32_t id, uintptr_t entity,
                              const std::string& path, int player_team) {
    auto e = events().event("monster_seen");
    e.add("id", id).add("path", path);
    const uintptr_t positioned = read_ptr(entity + o::kObjectPositioned);
    e.add("team", std::int32_t{read<std::uint16_t>(positioned + o::kPositionedTeam).value_or(0)});
    e.add("player_team", std::int32_t{player_team});
    e.add("flag8", (read<std::uint32_t>(entity + o::kObjectFlags).value_or(0) & 8) != 0);
    e.add("size", std::int32_t{read<std::int8_t>(positioned + o::kPositionedSize).value_or(-1)});
    const uintptr_t desc = read_ptr(index.find(entity, "Monster") + o::kMonsterDescriptor);
    const uintptr_t v = read_ptr(desc + o::kMonsterDescriptorVariety);
    e.add("variety", read_wcstr(read_ptr(v), 256).value_or("?"));
    e.add("name", read_wcstr(read_ptr(v + o::kVarietyName), 128).value_or("?"));
    e.add("level", read<std::uint32_t>(desc + o::kMonsterDescriptorLevel).value_or(0));
    e.add("is_boss", read<std::uint8_t>(desc + o::kMonsterDescriptorIsBoss).value_or(0) != 0);
    e.add("boss_bar", read<std::uint8_t>(v + o::kVarietyBossHealthBar).value_or(0) != 0);
    e.add("min_reach", read<std::int32_t>(v + o::kVarietyMinAttackDistance).value_or(-1));
    e.add("max_reach", read<std::int32_t>(v + o::kVarietyMaxAttackDistance).value_or(-1));
    e.add("behaviour", read<std::int32_t>(v + o::kVarietyBehaviour).value_or(-1));
    e.add("xp", read<std::int32_t>(v + o::kVarietyExperience).value_or(-1));
    e.add("damage_mult", read<std::int32_t>(v + o::kVarietyDamageMultiplier).value_or(-1));
    e.add("life_mult", read<std::int32_t>(v + o::kVarietyLifeMultiplier).value_or(-1));
    e.add("attack_speed", read<std::int32_t>(v + o::kVarietyAttackSpeed).value_or(-1));
    e.raw("tags", handle_ids(v + o::kVarietyTags));
    e.raw("granted_effects", handle_ids(v + o::kVarietyGrantedEffects));
    const uintptr_t omp = index.find(entity, "ObjectMagicProperties");
    if (omp != 0) {
        e.add("rarity", read<std::uint32_t>(omp + o::kObjectMagicPropertiesRarity).value_or(99));
        e.raw("implicit_mods", mod_ids(omp + o::kOmpImplicitMods));
        if (read_ptr(omp + o::kOmpModsPending) == 0) {
            e.raw("explicit_mods", mod_ids(omp + o::kOmpExplicitMods));
        }
    }
    // The runtime skills: each GrantedEffects Id.
    const uintptr_t actor = index.find(entity, "Actor");
    const uintptr_t manager = actor + o::kActorSkillManager;
    const uintptr_t sb = read_ptr(manager + o::kSkillManagerSkills);
    const uintptr_t se = read_ptr(manager + o::kSkillManagerSkills + 8);
    std::string skills = "[";
    for (uintptr_t p = sb; actor != 0 && sb != 0 && p < se && (p - sb) / 16 < 64; p += 16) {
        const uintptr_t asi = read_ptr(p);
        std::string sid;
        json_string(sid, read_wcstr(read_ptr(read_ptr(read_ptr(asi + o::kAsiGrantedEffectPerLevel))), 128)
                             .value_or("?"));
        skills += (skills.size() > 1 ? "," : "") + sid;
    }
    e.raw("skills", skills + "]");
    e.hex("actor_vt", vt_rva(actor));
    events().write(std::move(e));
}

// Ground effects within kProbeWithin (monsters.md "Ground effects"): logged
// when first seen and when gone.
void ActionProbe::watch_grounds(ComponentIndex& index,
                                const std::vector<std::pair<std::uint32_t, uintptr_t>>& nodes,
                                uintptr_t player, int player_team) {
    const double now = now_s();
    const Grid p = entity_grid(player);
    std::unordered_set<std::uint32_t> seen;
    for (const auto& [id, entity] : nodes) {
        const uintptr_t ge = index.find(entity, "GroundEffect");
        if (ge == 0) {
            continue;
        }
        const Grid g = entity_grid(entity);
        if (std::hypot(float(g.x - p.x), float(g.y - p.y)) > kProbeWithin) {
            continue;
        }
        seen.insert(id);
        if (!grounds_.try_emplace(id, now).second) {
            continue;
        }
        auto e = events().event("ground_effect");
        e.add("id", id).add("path", object_path(entity));
        const uintptr_t type = read_ptr(read_ptr(ge + o::kGroundEffectRow));
        e.add("type", read_wcstr(read_ptr(type), 128).value_or("?"));
        e.add("radius", read<std::int32_t>(ge + o::kGroundEffectRadius).value_or(-1));
        e.add("inner", read<std::int32_t>(ge + o::kGroundEffectInner).value_or(-1));
        e.add("length", read<std::int32_t>(ge + o::kGroundEffectLength).value_or(-1));
        e.add("angle", std::int32_t{read<std::uint16_t>(ge + o::kGroundEffectAngle).value_or(0)});
        e.add("time_left", read<float>(ge + o::kGroundEffectTimeLeft).value_or(-1.0f));
        e.add("ended", read<std::uint8_t>(ge + o::kGroundEffectEnded).value_or(0) != 0);
        const auto team = read<std::uint16_t>(read_ptr(entity + o::kObjectPositioned) + o::kPositionedTeam)
                              .value_or(0) & 0x7FFF;
        e.add("team", std::int32_t{team}).add("hostile", int(team) != player_team);
        e.raw("grid", grid_json(g)).raw("player_grid", grid_json(p));
        events().write(std::move(e));
    }
    for (auto it = grounds_.begin(); it != grounds_.end();) {
        if (seen.contains(it->first)) {
            ++it;
            continue;
        }
        auto e = events().event("ground_effect_end");
        e.add("id", it->first).add("lived_s", now - it->second);
        events().write(std::move(e));
        it = grounds_.erase(it);
    }
}

void ActionProbe::watch(ComponentIndex& index, std::uint32_t id, Tracked& t, uintptr_t player,
                        double now) {
    const uintptr_t actor = index.find(t.entity, "Actor");
    if (actor == 0) {
        return;
    }
    watch_detached(id, t, actor, now);
    const uintptr_t action = read_ptr(actor + o::kActorCurrentAction);
    const std::uint16_t action_id =
        action != 0 ? read<std::uint16_t>(action + o::kActionId).value_or(0) : 0;
    if (action != t.action || action_id != t.action_id) {
        if (t.action != 0 && t.type != o::kActionTypeMove) {
            auto e = events().event("monster_action_end");
            e.add("id", id).add("skill", t.skill).hex("type", t.type);
            e.add("ran_s", now - t.started).add("contact_seen", t.contact_seen);
            events().write(std::move(e));
        }
        t.action = action;
        t.action_id = action_id;
        t.type = action != 0 ? read<std::uint16_t>(action + o::kActionTypeKey).value_or(0) : 0;
        t.skill = action != 0 ? skill_of(action) : std::string();
        t.started = now;
        t.contact_at = -1.0f;
        t.contact_seen = false;
        if (action != 0 && t.type != o::kActionTypeMove) {
            log_start(index, id, t, actor, player);
        }
        return;
    }
    if (action == 0 || t.contact_seen || t.contact_at < 0.0f) {
        return;
    }
    const uintptr_t ac = read_ptr(actor + o::kActorAnimationController);
    const auto pos = read<float>(ac + o::kAnimationControllerTrack + o::kTrackPosition);
    if (pos && *pos >= t.contact_at) {
        t.contact_seen = true;
        auto e = events().event("monster_contact");
        e.add("id", id).add("skill", t.skill).hex("type", t.type);
        e.add("after_s", now - t.started).add("pos", *pos);
        const uintptr_t target = read_ptr(action + o::kActionTargetEntity);
        e.add("at_player", target == player);
        events().write(std::move(e));
    }
}

void ActionProbe::log_start(ComponentIndex& index, std::uint32_t id, Tracked& t, uintptr_t actor,
                            uintptr_t player) {
    const uintptr_t a = t.action;
    auto e = events().event("monster_action");
    e.add("id", id).add("path", t.path).add("skill", t.skill).hex("type", t.type);
    e.hex("vt", vt_rva(a)).add("action_id", t.action_id);
    const uintptr_t ge = granted_effect_of(a);
    e.add("skill_id", read<std::int32_t>(ge + o::kGrantedEffectSkillId).value_or(-1));
    const uintptr_t active = read_ptr(ge + o::kGrantedEffectActiveSkill);
    e.add("active_skill", read_wcstr(read_ptr(active), 128).value_or("?"));
    const uintptr_t at = read_ptr(active + o::kActiveSkillActionType);
    e.add("skill_action", read_wcstr(read_ptr(at), 128).value_or("?"));
    e.hex("skill_action_key", read<std::uint16_t>(at + 8).value_or(0));
    const auto flags = read<std::uint16_t>(a + o::kActionFlags).value_or(0);
    e.hex("flags", flags).add("completion", read<std::int32_t>(a + o::kActionCompletionPoint).value_or(-1));
    const uintptr_t target = read_ptr(a + o::kActionTargetEntity);
    e.add("target_id", target != 0 ? read<std::uint32_t>(target + 0x88).value_or(0) : 0u);
    e.add("at_player", target == player);
    e.raw("target_grid", grid_json(read_grid(a + o::kActionTargetGrid)));
    e.raw("self_grid", grid_json(entity_grid(t.entity)));
    e.raw("player_grid", grid_json(entity_grid(player)));
    if ((flags & o::kActionFlagOrigin) != 0) {
        e.raw("origin", grid_json(read_grid(a + o::kActionOrigin)));
    }
    e.add("active_s", read<float>(a + o::kActionActiveTime).value_or(-1.0f));

    if (t.type == o::kActionTypeGeometryAttack || t.type == o::kActionTypeGeometrySpell) {
        const uintptr_t row = read_ptr(a + o::kGeometryAttackRow);
        e.add("geo_id", read<std::int32_t>(row).value_or(-1));
        e.add("geo_shape", read<std::int32_t>(row + o::kGeometryRowShape).value_or(-1));
        e.add("geo_delay_ms", read<std::int32_t>(row + o::kGeometryRowDelayMs).value_or(-1));
        e.add("geo_duration_ms", read<std::int32_t>(row + o::kGeometryRowDurationMs).value_or(-1));
        e.add("geo_angle", read<std::int32_t>(row + o::kGeometryRowAngle).value_or(-1));
    }

    // The animation: the game's get_current_animation reaches the controller
    // through the Animated component's object; Actor+0x240 is said to be the
    // same one.
    const uintptr_t animated = read_ptr(index.find(t.entity, "Animated") + o::kAnimatedObject);
    const uintptr_t ac = index.find(animated, "AnimationController");
    e.add("ac_is_actor_240", ac != 0 && ac == read_ptr(actor + o::kActorAnimationController));
    const uintptr_t layer = read_ptr(a + o::kActionLayer);
    if (layer != 0 && read<std::uint8_t>(layer + 0x1A).value_or(0) != 0) {
        e.add("layer10", true);  // not the main track: not read
        events().write(std::move(e));
        return;
    }
    const uintptr_t track = ac + o::kAnimationControllerTrack;
    const auto index_ = read<std::int32_t>(track + o::kTrackIndex).value_or(-1);
    const float pos = read<float>(track + o::kTrackPosition).value_or(-1.0f);
    const float speed = read<float>(track + o::kTrackSpeed).value_or(0.0f);
    const float start = read<float>(track + o::kTrackStart).value_or(0.0f);
    const float end = read<float>(track + o::kTrackEnd).value_or(0.0f);
    e.add("anim", index_).add("pos", pos).add("speed", speed).add("start", start).add("end", end);
    e.add("global_speed", read<float>(ac + o::kAnimationControllerSpeed).value_or(-1.0f));
    e.add("ignore_global", read<std::uint8_t>(track + o::kTrackIgnoreGlobal).value_or(0) != 0);

    std::string list = "[";
    float contact = -1.0f;
    float contact_alt = -1.0f;
    const uintptr_t meta = read_ptr(track + o::kTrackMeta);
    if (meta != 0 && index_ >= 0) {
        const uintptr_t outer = read_ptr(meta + o::kMetaEvents);
        const uintptr_t inner = outer + 24 * static_cast<uintptr_t>(index_);
        const uintptr_t b = read_ptr(inner);
        const uintptr_t en = read_ptr(inner + 8);
        for (uintptr_t p = b; p != 0 && p < en && (p - b) / 8 < kMaxEvents; p += 8) {
            const uintptr_t ev = read_ptr(p);
            const float time = read<float>(ev + o::kEventTime).value_or(-1.0f);
            const auto hash = read<std::uint16_t>(ev + o::kEventHash).value_or(0);
            std::string name;
            json_string(name, read_string(ev + o::kEventName));
            list += std::format("{}{{\"t\":{:.3f},\"vt\":\"0x{:x}\",\"hash\":\"0x{:04x}\",\"name\":{}}}",
                                list.size() > 1 ? "," : "", time, vt_rva(ev), hash, name);
            if (hash == o::kEventContact && contact < 0.0f) {
                contact = time;
            }
            if (hash == o::kEventContactAlt && contact_alt < 0.0f) {
                contact_alt = time;
            }
        }
    }
    list += "]";
    e.raw("events", list);
    float melee_from = -1.0f;
    if (meta != 0 && index_ >= 0) {
        e.raw("melee", melee_patterns(meta, index_, melee_from));
    }
    // As the game's Action::get_time_until_contact: the alternative event
    // first, then "contact"; the global speed left out.
    t.contact_at = contact_alt >= 0.0f ? contact_alt : contact;
    // Melee animations have no contact event: their first damage pattern's
    // first key frame, read as a fraction of the animation (guess, from the
    // events' timing; monster_contact against player_damaged settles it).
    if (t.contact_at < 0.0f && melee_from >= 0.0f) {
        t.contact_at = start + melee_from * (end - start);
        e.add("contact_from", "melee");
    }
    if (t.contact_at >= 0.0f && speed > 0.0f) {
        e.add("contact_in_s", t.contact_at > pos ? (t.contact_at - pos) / speed : 0.0f);
    }
    if (speed > 0.0f) {
        e.add("anim_left_s", (end - start - pos) / speed);
    }
    events().write(std::move(e));
}

// Delayed hits: GeometryAttack clones the action onto the Actor's detached
// list, with its delay and elapsed time.
void ActionProbe::watch_detached(std::uint32_t id, Tracked& t, uintptr_t actor, double now) {
    const std::vector<uintptr_t> list = ptr_vector(actor + o::kActorDetachedActions, 256);
    std::unordered_set<uintptr_t> present(list.begin(), list.end());
    for (auto it = t.detached.begin(); it != t.detached.end();) {
        if (present.contains(it->first)) {
            ++it;
            continue;
        }
        auto e = events().event("monster_detached_end");
        e.add("id", id).hex("clone", it->first).add("lived_s", now - it->second);
        events().write(std::move(e));
        it = t.detached.erase(it);
    }
    for (const uintptr_t c : list) {
        if (t.detached.contains(c)) {
            continue;
        }
        t.detached.emplace(c, now);
        auto e = events().event("monster_detached");
        const auto type = read<std::uint16_t>(c + o::kActionTypeKey).value_or(0);
        e.add("id", id).hex("clone", c).hex("type", type).add("skill", skill_of(c));
        e.hex("vt", vt_rva(c));
        if (type == o::kActionTypeGeometryAttack || type == o::kActionTypeGeometrySpell) {
            e.add("delayed", read<std::uint8_t>(c + o::kGeometryCloneDelayed).value_or(0));
            e.add("delay", read<float>(c + o::kGeometryCloneDelay).value_or(-1.0f));
            e.add("elapsed", read<float>(c + o::kGeometryCloneElapsed).value_or(-1.0f));
            e.add("duration", read<float>(c + o::kGeometryCloneDuration).value_or(-1.0f));
            e.raw("target", std::format("[{},{}]", grid_json(read_grid(c + o::kGeometryCloneTarget)),
                                        grid_json(read_grid(c + o::kGeometryCloneTarget + 8))));
        }
        events().write(std::move(e));
    }
}

void ActionProbe::watch_player(ComponentIndex& index, uintptr_t player) {
    const uintptr_t life = index.find(player, "Life");
    const auto hp = read<std::int32_t>(life + o::kLifeLife + o::kPoolCurrent);
    const auto es = read<std::int32_t>(life + o::kLifeEs + o::kPoolCurrent);
    if (!hp || !es) {
        return;
    }
    if (life_ >= 0 && (*hp < life_ || *es < es_)) {
        auto e = events().event("player_damaged");
        e.add("life", static_cast<std::int64_t>(*hp) - life_).add("es", static_cast<std::int64_t>(*es) - es_);
        events().write(std::move(e));
    }
    life_ = *hp;
    es_ = *es;
}

}  // namespace poe2::game
