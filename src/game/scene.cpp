#include "game/scene.hpp"

#include "base/event_log.hpp"
#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"
#include "game/pattern.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <string_view>
#include <unordered_set>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

// How often the marks are read again.
constexpr double kMarksEvery = 0.25;
// Within this many cells of the player the game holds every entity there is
// (docs/game/entities.md "How far the game holds entities": monsters and
// chests seen held up to ~185): a remembered mark there that it does not hold
// is gone.
constexpr float kHeldWithin = 150.0f;
// Strongboxes' metadata (docs/game/entities.md "Strongboxes").
constexpr std::string_view kStrongboxes = "Metadata/Chests/StrongBoxes/";

double now_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// The VitalPool at `pool`, its max less the reservation as
// VitalPool::get_reserved counts it (flat plus ceil(pct * max / 10000)).
std::optional<Pool> read_pool(uintptr_t pool) {
    const auto current = read<std::int32_t>(pool + o::kPoolCurrent);
    const auto max = read<std::int32_t>(pool + o::kPoolMax);
    const auto flat = read<std::int32_t>(pool + o::kPoolReservedFlat);
    const auto pct = read<std::int32_t>(pool + o::kPoolReservedPct);
    if (!current || !max || !flat || !pct) {
        return std::nullopt;
    }
    const std::int64_t by_pct = (static_cast<std::int64_t>(*pct) * *max + 9999) / 10000;
    const auto unreserved = static_cast<int>(std::max<std::int64_t>(*max - *flat - by_pct, 0));
    return Pool{*current, unreserved};
}

// The game's getters of a delayed geometry hit's sizes (offsets.hpp), found
// once; null with `why` when one is not.
struct GeometrySites {
    std::uintptr_t radius = 0;
    std::uintptr_t length = 0;
    std::uintptr_t width = 0;
    std::uintptr_t cone_angle = 0;
};
const GeometrySites* geometry_sites(std::string* why) {
    static std::optional<GeometrySites> found;
    static std::string failed;
    if (found) {
        return &*found;
    }
    if (!failed.empty()) {
        *why = failed;
        return nullptr;
    }
    GeometrySites g;
    bool ok = true;
    for (const auto& [aob, at, name] :
         {std::tuple{o::kGeometryGetRadiusAob, &g.radius, "get_radius"},
          std::tuple{o::kGeometryGetLengthAob, &g.length, "get_length"},
          std::tuple{o::kGeometryGetWidthAob, &g.width, "get_width"},
          std::tuple{o::kGeometryGetConeAngleAob, &g.cone_angle, "get_cone_angle"}}) {
        std::string w;
        const auto hit = find_unique(aob, &w);
        if (!hit) {
            failed += std::string("GeometryAttackBase::") + name + ": " + w + "; ";
            ok = false;
        } else {
            *at = *hit;
        }
    }
    if (!ok) {
        *why = failed;
        return nullptr;
    }
    found = g;
    return &*found;
}
using GeometryRadiusFn = float (*)(uintptr_t action, uintptr_t unused);
using GeometrySizeFn = float (*)(uintptr_t action);

// At most this many animation events or melee entries are looked through.
constexpr std::uint64_t kMaxEvents = 256;
// At most this many handler sets are followed up an action's chain, and
// entries looked through in one.
constexpr int kMaxHandlerSets = 8;
constexpr std::uint64_t kMaxHandlerEntries = 4096;

// An MSVC std::string at `at` (inline while its capacity is under 16; size
// at +0x10, capacity at +0x18).
std::optional<std::string> read_std_string(uintptr_t at) {
    const auto size = read<std::uint64_t>(at + 0x10);
    const auto cap = read<std::uint64_t>(at + 0x18);
    if (!size || !cap || *size > 255 || *cap < *size) {
        return std::nullopt;
    }
    if (*size == 0) {
        return std::string();
    }
    return read_cstr(*cap < 16 ? at : read_ptr(at), *size + 1);
}

// maybe_type_id_hash: the game's hash of a handler's name (seed 0).
std::uint32_t type_id_hash(std::string_view s) {
    constexpr std::uint32_t m = 0x5BD1E995;
    // Each byte widened as the game's signed char is.
    const auto ch = [](char c) { return static_cast<std::uint32_t>(static_cast<std::uint16_t>(c)); };
    std::uint32_t h = 2u * static_cast<std::uint32_t>(s.size());
    std::size_t i = 0;
    for (; s.size() - i >= 2; i += 2) {
        std::uint32_t k = (ch(s[i]) | (ch(s[i + 1]) << 16)) * m;
        k = (k ^ (k >> 24)) * m;
        h = (h * m) ^ k;
    }
    if (s.size() - i == 1) {
        h = (h ^ ch(s[i])) * m;
    }
    h = (h ^ (h >> 13)) * m;
    return h ^ (h >> 15);
}

// Whether animation event `name` runs scripted handlers on `action`, as
// Actions::Action::OnStandardEvent dispatches it: "on_event_<name>" looked
// up in the action's handler set, then up its parents (its skill instance,
// ...); an entry with no handlers counts as none (docs/game/monsters.md
// "Scripted events").
bool has_event_handler(uintptr_t action, std::string_view name) {
    const std::uint32_t key = type_id_hash(std::string("on_event_") + std::string(name));
    uintptr_t set = action + o::kActionEventHandlers;
    for (int depth = 0; set != 0 && depth < kMaxHandlerSets; ++depth) {
        const uintptr_t b = read_ptr(set + o::kHandlerSetEntries);
        const uintptr_t e = read_ptr(set + o::kHandlerSetEntries + 8);
        // The lower bound of the key, as maybe_EventHandlerSet::find.
        std::uint64_t lo = 0;
        std::uint64_t n = b != 0 && e > b ? (e - b) / o::kHandlerEntrySize : 0;
        n = std::min(n, kMaxHandlerEntries);
        while (n > 0) {
            const std::uint64_t half = n / 2;
            if (read<std::uint32_t>(b + (lo + half) * o::kHandlerEntrySize).value_or(0) < key) {
                lo += half + 1;
                n -= half + 1;
            } else {
                n = half;
            }
        }
        const uintptr_t p = b + lo * o::kHandlerEntrySize;
        if (b != 0 && p < e && read<std::uint32_t>(p).value_or(0) == key) {
            const uintptr_t hb = read_ptr(p + o::kHandlerEntryHandlers);
            if (hb != 0 && hb != read_ptr(p + o::kHandlerEntryHandlers + 8)) {
                return true;
            }
        }
        set = read_ptr(set + o::kHandlerSetParent);
    }
    return false;
}

// The sizes of an action's handler sets up its chain, as JSON (to check the
// chain live).
std::string handler_set_sizes(uintptr_t action) {
    std::string out = "[";
    uintptr_t set = action + o::kActionEventHandlers;
    for (int depth = 0; set != 0 && depth < kMaxHandlerSets; ++depth) {
        const uintptr_t b = read_ptr(set + o::kHandlerSetEntries);
        const uintptr_t e = read_ptr(set + o::kHandlerSetEntries + 8);
        out += std::format("{}{}", depth > 0 ? "," : "",
                           b != 0 && e >= b ? (e - b) / o::kHandlerEntrySize : 0);
        set = read_ptr(set + o::kHandlerSetParent);
    }
    return out + "]";
}

int team_of(uintptr_t entity) {
    return read<std::uint16_t>(read_ptr(entity + o::kObjectPositioned) + o::kPositionedTeam)
               .value_or(0) &
           0x7FFF;
}

// An entity's position in grid cells (its world position / kWorldPerGrid).
std::optional<std::pair<float, float>> grid_of(uintptr_t entity) {
    const uintptr_t pos = read_ptr(entity + o::kObjectPositioned);
    const auto x = read<float>(pos + o::kPositionedWorld);
    const auto y = read<float>(pos + o::kPositionedWorld + 4);
    if (!x || !y) {
        return std::nullopt;
    }
    return std::pair{*x / o::kWorldPerGrid, *y / o::kWorldPerGrid};
}

// A ground effect's radius growth (GroundEffect::growth_factor): towards
// (percent + 100) / 100 over its duration.
float growth_factor(uintptr_t growth) {
    const auto percent = read<std::int32_t>(growth + 4).value_or(0);
    const float duration = read<float>(growth + 8).value_or(0.0f);
    const float elapsed = read<float>(growth + 12).value_or(0.0f);
    const float f = std::max(0.0f, (static_cast<float>(percent) + 100.0f) / 100.0f);
    return duration > elapsed ? 1.0f + (f - 1.0f) * (elapsed / duration) : f;
}

// GroundEffect::scaled_size: `base` grown by both growths when either is set.
float scaled_size(uintptr_t ground, std::int32_t base) {
    const auto set = [&](std::uint32_t at) {
        return read<std::int32_t>(ground + at).value_or(0) != 0 &&
               read<std::int32_t>(ground + at + 4).value_or(0) != 0;
    };
    if (!set(o::kGroundEffectGrowth) && !set(o::kGroundEffectGrowth2)) {
        return static_cast<float>(base);
    }
    return static_cast<float>(static_cast<std::int32_t>(
        static_cast<float>(base) * growth_factor(ground + o::kGroundEffectGrowth) *
        growth_factor(ground + o::kGroundEffectGrowth2)));
}

// A ground effect's kind, by its GroundEffectTypes Id.
Ground ground_kind(std::string_view id) {
    const auto has = [&](std::initializer_list<std::string_view> words) {
        return std::ranges::any_of(words, [&](std::string_view w) { return id.find(w) != id.npos; });
    };
    if (has({"Chill", "Frozen", "Freez", "Ice", "Cold"})) {
        return Ground::Cold;
    }
    if (has({"Burn", "Fire", "Ignit", "Flame"})) {
        return Ground::Fire;
    }
    if (has({"Caustic", "Poison", "Chaos", "Desecrat", "Toxic"})) {
        return Ground::Chaos;
    }
    if (has({"Shock", "Lightning", "Electr"})) {
        return Ground::Lightning;
    }
    return Ground::Other;
}

}  // namespace

double scene_clock() {
    return now_s();
}

const Scene& Reader::update() {
    read_scene();
    // Why it is not readable, logged as it changes.
    const std::string why = scene_.ok ? std::string() : scene_.why;
    if (why != logged_why_) {
        logged_why_ = why;
        auto e = events().event("scene");
        e.add("ok", scene_.ok).add("why", why);
        events().write(std::move(e));
    }
    return scene_;
}

const Scene& Reader::read_scene() {
    Scene& s = scene_;
    s.ok = false;
    // The offsets are of one build: another is not read at all.
    if (image().timestamp != o::kBuild) {
        s.why = std::format("the game is build 0x{:08x}, the offsets are of 0x{:08x}",
                            image().timestamp, o::kBuild);
        return s;
    }
    const Roots r = read_roots();
    if (r.in_game == 0 || r.world == 0 || r.player == 0) {
        s.why = r.the_game == 0 ? "the game's globals are unreadable"
                : r.in_game == 0 ? "not in game"
                                 : "no area or no local player";
        return s;
    }
    if (r.world != s.world) {
        // A new area: its types and entities are new too.
        log_marks_left();
        s.world = r.world;
        index_.clear();
        logged_no_rarity_ = false;
        logged_grounds_.clear();
        logged_skips_.clear();
        geometry_.clear();
        held_.clear();
        flights_.clear();
        landing_.clear();
        last_pool_ = -1;
        s.projectiles.clear();
        s.marks.clear();
        s.grounds.clear();
        s.attacks.clear();
        known_.clear();
        marks_at_ = -1e9;
        const uintptr_t area = read_ptr(r.world + o::kWorldArea);
        s.area_id = read_wcstr(read_ptr(area), 128).value_or("?");
        s.area_name = read_wcstr(read_ptr(area + 8), 128).value_or("?");
        auto e = events().event("area");
        e.add("id", s.area_id).add("name", s.area_name);
        events().write(std::move(e));
    }

    const uintptr_t pos = read_ptr(r.player + o::kObjectPositioned);
    const auto wx = read<float>(pos + o::kPositionedWorld);
    const auto wy = read<float>(pos + o::kPositionedWorld + 4);
    if (!wx || !wy) {
        s.why = "the player's position is unreadable";
        return s;
    }
    s.player_x = *wx / o::kWorldPerGrid;
    s.player_y = *wy / o::kWorldPerGrid;
    const uintptr_t life = index_.find(r.player, "Life");
    const auto life_pool = read_pool(life + o::kLifeLife);
    const auto mana_pool = read_pool(life + o::kLifeMana);
    const auto es_pool = read_pool(life + o::kLifeEs);
    const auto paused = read<std::uint8_t>(r.world + o::kWorldPaused);
    if (!life_pool || !mana_pool || !es_pool || !paused) {
        s.why = "the player's life or the world's pause is unreadable";
        return s;
    }
    s.life = *life_pool;
    s.mana = *mana_pool;
    s.es = *es_pool;
    s.paused = *paused != 0;
    log_action(r.player);
    if (const double t = now_s(); t - marks_at_ >= kMarksEvery) {
        marks_at_ = t;
        read_marks(r.world, r.player);
    }
    read_attacks();
    read_damage(r.player, now_s());
    read_projectiles(r.world, team_of(r.player), now_s());
    s.ok = true;
    s.why.clear();
    return s;
}

// ObjectMagicProperties' rarity (docs/game/entities.md). Without the
// component: normal, unless `needed`. False (logged once an area) when it is
// needed and missing, or not 0..3: the entity is left off the map.
bool Reader::read_rarity(uintptr_t entity, bool needed, Rarity* out) {
    const uintptr_t omp = index_.find(entity, "ObjectMagicProperties");
    *out = Rarity::Normal;
    if (omp == 0 && !needed) {
        return true;
    }
    const auto rarity = read<std::uint32_t>(omp + o::kObjectMagicPropertiesRarity);
    if (omp != 0 && rarity && *rarity <= static_cast<std::uint32_t>(Rarity::Unique)) {
        *out = static_cast<Rarity>(*rarity);
        return true;
    }
    if (!logged_no_rarity_) {
        logged_no_rarity_ = true;
        auto e = events().event("marks");
        e.add("ok", false).add("why", "a mark without a rarity of 0..3");
        e.add("path", object_path(entity));
        e.add("rarity", static_cast<std::int64_t>(rarity.value_or(~0u)));
        events().write(std::move(e));
    }
    return false;
}

void Reader::read_marks(uintptr_t world, uintptr_t player) {
    const double now = now_s();
    const int player_team = team_of(player);
    scene_.grounds.clear();
    std::unordered_set<std::uint32_t> held;
    const uintptr_t mgr = world + o::kWorldEntityManager;
    for (const auto& [at, active] : {std::pair{o::kEntityMapA, true}, std::pair{o::kEntityMapB, false}}) {
        std::vector<std::pair<std::uint32_t, uintptr_t>> nodes;
        if (!map_values(mgr + at, 100000, &nodes)) {
            continue;
        }
        for (const auto& [id, entity] : nodes) {
            if (entity == player) {
                continue;
            }
            held.insert(id);
            Mark m;
            m.id = id;
            m.active = active;
            const bool monster = index_.find(entity, "Monster") != 0;
            m.moves = monster;
            bool marked = true;
            if (const uintptr_t icon = index_.find(entity, "MinimapIcon"); icon != 0) {
                m.name = read_wcstr(read_ptr(read_ptr(icon + o::kMinimapIconRow)), 96).value_or("");
                const auto hidden = read<std::uint8_t>(icon + o::kMinimapIconHidden);
                const uintptr_t chest = index_.find(entity, "Chest");
                if (chest != 0 && object_path(entity).starts_with(kStrongboxes)) {
                    const auto opened = read<std::uint8_t>(chest + o::kChestOpened);
                    const auto locked = read<std::uint8_t>(chest + o::kChestLocked);
                    m.kind = MarkKind::Strongbox;
                    marked = hidden && opened && locked;
                    if (marked) {
                        m.icon_hidden = *hidden != 0;
                        m.encounter = *opened != 0   ? Encounter::Done
                                      : *locked != 0 ? Encounter::Running
                                                     : Encounter::Ready;
                    }
                } else {
                    // What the game hides (an NPC's selves not here now, some
                    // area transitions) stays hidden.
                    m.kind = MarkKind::Icon;
                    marked = hidden && *hidden == 0;
                }
            } else if (monster) {
                const auto life =
                    read<std::int32_t>(index_.find(entity, "Life") + o::kLifeLife + o::kPoolCurrent);
                marked = team_of(entity) != player_team && life && *life > 0;
                m.kind = MarkKind::Monster;
                // Every hostile monster has one (the capture's "monsters" check).
                marked = marked && read_rarity(entity, true, &m.rarity);
                // Its reach: the variety's maximum attack distance, from its
                // edge (docs/game/monsters.md "maximum_attack_distance").
                const uintptr_t variety = read_ptr(
                    read_ptr(index_.find(entity, "Monster") + o::kMonsterDescriptor) +
                    o::kMonsterDescriptorVariety);
                const auto reach = read<std::int32_t>(variety + o::kVarietyMaxAttackDistance);
                const auto size = read<std::int8_t>(read_ptr(entity + o::kObjectPositioned) +
                                                    o::kPositionedSize);
                if (reach && size) {
                    m.reach = static_cast<float>(*reach + *size);
                }
            } else if (index_.find(entity, "Player") != 0) {
                marked = false;
            } else if (const uintptr_t ground = index_.find(entity, "GroundEffect"); ground != 0) {
                read_ground(entity, ground, player_team, now);
                marked = false;
            } else if (const uintptr_t chest = index_.find(entity, "Chest"); chest != 0) {
                const auto opened = read<std::uint8_t>(chest + o::kChestOpened);
                m.kind = MarkKind::Chest;
                marked = opened && *opened == 0 && read_rarity(entity, false, &m.rarity);
            } else if (index_.find(entity, "InteractionAction") != 0) {
                const auto targetable = read<std::uint8_t>(index_.find(entity, "Targetable") +
                                                           o::kTargetableTargetable);
                marked = targetable && *targetable != 0 && index_.find(entity, "WorldItem") == 0;
                m.kind = MarkKind::Interactable;
            } else {
                marked = false;
            }
            const uintptr_t pos = read_ptr(entity + o::kObjectPositioned);
            const auto x = read<float>(pos + o::kPositionedWorld);
            const auto y = read<float>(pos + o::kPositionedWorld + 4);
            if (!marked || !x || !y) {
                // Held but not marked (dead, an icon taken away): forgotten.
                known_.erase(id);
                continue;
            }
            m.x = *x / o::kWorldPerGrid;
            m.y = *y / o::kWorldPerGrid;
            known_[id] = Known{std::move(m), entity, now, true};
        }
    }

    scene_.marks.clear();
    for (auto it = known_.begin(); it != known_.end();) {
        Known& k = it->second;
        if (!held.contains(it->first)) {
            const float d = std::hypot(k.mark.x - scene_.player_x, k.mark.y - scene_.player_y);
            if (k.held) {
                left_at_.push_back(d);
                k.held = false;
                k.entity = 0;
            }
            k.mark.unseen_s = static_cast<float>(now - k.seen_at);
            // Near enough that the game would hold it: gone. A mark that moves
            // is a guess for only so long.
            if (d < kHeldWithin || (k.mark.moves && k.mark.unseen_s > kLastSeenFor)) {
                it = known_.erase(it);
                continue;
            }
        } else {
            k.mark.unseen_s = 0.0f;
        }
        scene_.marks.push_back(k.mark);
        ++it;
    }
}

// A hostile ground effect, when it is a circle or a ring (the shapes seen
// live); another shape, or a kind without a colour, is logged once an area.
void Reader::read_ground(uintptr_t entity, uintptr_t ground, int player_team, double now) {
    if (team_of(entity) == player_team ||
        read<std::uint8_t>(ground + o::kGroundEffectEnded).value_or(1) != 0) {
        return;
    }
    const uintptr_t type = read_ptr(read_ptr(ground + o::kGroundEffectRow));
    const std::string id = read_wcstr(read_ptr(type), 128).value_or("?");
    const auto radius = read<std::int32_t>(ground + o::kGroundEffectRadius);
    const auto inner = read<std::int32_t>(ground + o::kGroundEffectInner);
    const auto length = read<std::int32_t>(ground + o::kGroundEffectLength);
    const auto angle = read<std::uint16_t>(ground + o::kGroundEffectAngle);
    const auto left = read<float>(ground + o::kGroundEffectTimeLeft);
    const auto at = grid_of(entity);
    if (!radius || !inner || !length || !angle || !left || !at) {
        return;
    }
    const bool drawn = *length == 0 && (*angle == 0 || *angle >= 360);
    const Ground kind = ground_kind(id);
    if (!drawn || kind == Ground::Other) {
        const std::string key = std::format("{}:{}:{}", id, *length, *angle);
        if (logged_grounds_.find(key + ";") == std::string::npos) {
            logged_grounds_ += key + ";";
            auto e = events().event("ground_effect");
            e.add("ok", drawn).add("why", drawn ? "a kind without a colour" : "a shape not drawn");
            e.add("type", id).add("radius", *radius).add("inner", *inner);
            e.add("length", *length).add("angle", std::int32_t{*angle});
            e.add("path", object_path(entity));
            events().write(std::move(e));
        }
        if (!drawn) {
            return;
        }
    }
    GroundEffect g;
    g.x = at->first;
    g.y = at->second;
    g.radius = scaled_size(ground, *radius);
    g.inner = static_cast<float>(*inner);
    g.kind = kind;
    g.ends_at = std::isinf(*left) ? std::numeric_limits<double>::infinity() : now + *left;
    scene_.grounds.push_back(g);
}

namespace {

std::string skill_of(uintptr_t action) {
    const uintptr_t granted =
        read_ptr(read_ptr(read_ptr(action + o::kActionSkill) + o::kAsiGrantedEffectPerLevel));
    return action != 0 ? read_wcstr(read_ptr(granted), 128).value_or("?") : "-";
}

}  // namespace

// The attacks of the hostile monsters held near the player, as they are
// this frame.
// Those not shown are logged (log_skipped): the monsters asleep (in the
// inactive entity map) are read only for that.
void Reader::read_attacks() {
    scene_.attacks.clear();
    const double now = now_s();
    for (const auto& [id, k] : known_) {
        const float d = std::hypot(k.mark.x - scene_.player_x, k.mark.y - scene_.player_y);
        if (!k.held || k.entity == 0 || k.mark.kind != MarkKind::Monster || d > kAttacksWithin ||
            read<std::uint32_t>(k.entity + o::kObjectId).value_or(0) != id) {
            continue;
        }
        Attack a;
        const AttackRead r = read_attack(k.entity, d, &a);
        const uintptr_t action =
            read_ptr(index_.find(k.entity, "Actor") + o::kActorCurrentAction);
        const bool drawn = r == AttackRead::Drawn && k.mark.active;
        if (drawn) {
            a.hits_until = a.hit_at;
            a.id = id;
            a.source = action;
            a.skill = skill_of(action);
            if (damage_.loaded()) {
                a.damage = damage_.hit(action);
            }
            scene_.attacks.push_back(a);
        } else if (r == AttackRead::Drawn || r == AttackRead::Past) {
            if (!k.mark.active) {
                log_skipped(k.entity, action, "asleep (inactive entity map)", d);
            }
        } else if (r == AttackRead::NoAnimation) {
            log_skipped(k.entity, action, "no animation", d);
        } else if (r == AttackRead::NoContact) {
            log_skipped(k.entity, action, "no contact event, no melee pattern", d);
        } else if (r == AttackRead::NoSwing) {
            log_skipped(k.entity, action, "melee swing's origin or direction not read", d);
        }
        read_detached(k.entity, id, d, now);
    }
    for (auto it = geometry_.begin(); it != geometry_.end();) {
        it = it->second.seen ? std::next(it) : geometry_.erase(it);
    }
    for (auto& [_, g] : geometry_) {
        g.seen = false;
    }
    hold_attacks(now);
}

void Reader::hold_attacks(double now) {
    for (Attack& a : scene_.attacks) {
        a.shown_until = a.hits_until + kAttackFade;
        auto [it, fresh] = held_.try_emplace(a.source);
        if (fresh) {
            it->second.first_seen = now;
        }
        it->second.attack = a;
        it->second.last_seen = now;
    }
    const std::size_t live = scene_.attacks.size();
    for (auto it = held_.begin(); it != held_.end();) {
        const Held& h = it->second;
        if (h.last_seen == now) {
            ++it;
            continue;
        }
        const double until = std::min(h.attack.hits_until, h.last_seen) + kAttackFade;
        const bool taken_over =
            std::any_of(scene_.attacks.begin(), scene_.attacks.begin() + static_cast<std::ptrdiff_t>(live),
                        [&](const Attack& b) {
                            return b.id == h.attack.id && b.skill == h.attack.skill &&
                                   held_.at(b.source).first_seen > h.last_seen;
                        });
        if (now >= until || taken_over) {
            it = held_.erase(it);
            continue;
        }
        Attack copy = h.attack;
        copy.shown_until = until;
        scene_.attacks.push_back(std::move(copy));
        ++it;
    }
}


void Reader::log_skipped(uintptr_t entity, uintptr_t action, const char* why, float distance) {
    std::string path = object_path(entity);
    if (const auto at = path.rfind('@'); at != std::string::npos) {
        path.resize(at);
    }
    const auto type = read<std::uint16_t>(action + o::kActionTypeKey).value_or(0);
    const std::string key = std::format("{}|{:04x}|{}", path, type, why);
    if (!logged_skips_.insert(key).second) {
        return;
    }
    // Its skill: GrantedEffects and ActiveSkills Ids (docs/game/monsters.md
    // "The skill behind an action").
    const uintptr_t granted =
        read_ptr(read_ptr(read_ptr(action + o::kActionSkill) + o::kAsiGrantedEffectPerLevel));
    const uintptr_t active = read_ptr(granted + o::kGrantedEffectActiveSkill);
    const uintptr_t ac = read_ptr(index_.find(entity, "Actor") + o::kActorAnimationController);
    const uintptr_t track = ac + o::kAnimationControllerTrack;
    auto e = events().event("attack_skipped");
    e.add("why", why).add("path", path).add("distance", distance);
    e.hex("type", type).hex("vt", vt_rva(action));
    e.add("granted_effect", read_wcstr(read_ptr(granted), 128).value_or("?"));
    e.add("active_skill", read_wcstr(read_ptr(active), 128).value_or("?"));
    e.add("animation_controller", ac != 0);
    if (ac != 0) {
        e.add("anim_index", read<std::int32_t>(track + o::kTrackIndex).value_or(-1));
        e.add("anim_meta", read_ptr(track + o::kTrackMeta) != 0);
        e.add("anim_pos", read<float>(track + o::kTrackPosition).value_or(-1.0f));
        e.add("anim_len", read<float>(track + o::kTrackEnd).value_or(-1.0f) -
                              read<float>(track + o::kTrackStart).value_or(0.0f));
    }
    events().write(std::move(e));
}

void Reader::log_scripted(uintptr_t entity, uintptr_t action,
                          const std::vector<std::pair<float, std::string>>& named,
                          const std::vector<bool>& handled, float distance) {
    std::string path = object_path(entity);
    if (const auto at = path.rfind('@'); at != std::string::npos) {
        path.resize(at);
    }
    const std::string skill = skill_of(action);
    if (!logged_skips_.insert(std::format("scripted|{}|{}", path, skill)).second) {
        return;
    }
    std::string list = "[";
    for (std::size_t i = 0; i < named.size(); ++i) {
        std::string name;
        json_string(name, named[i].second);
        list += std::format("{}{{\"name\":{},\"t\":{:.3f},\"handled\":{}}}", i > 0 ? "," : "",
                            name, named[i].first, handled[i] ? "true" : "false");
    }
    auto e = events().event("scripted_events");
    e.add("path", path).add("granted_effect", skill).add("distance", distance);
    e.hex("type", read<std::uint16_t>(action + o::kActionTypeKey).value_or(0));
    e.raw("events", list + "]");
    e.raw("handler_sets", handler_set_sizes(action));
    events().write(std::move(e));
}

namespace {

// An entity's cell (Positioned's grid), as the geometry code reads it.
std::optional<std::pair<float, float>> cell_of(uintptr_t entity) {
    const uintptr_t pos = read_ptr(entity + o::kObjectPositioned);
    const auto x = read<std::int32_t>(pos + o::kPositionedGrid);
    const auto y = read<std::int32_t>(pos + o::kPositionedGrid + 4);
    if (entity == 0 || !x || !y) {
        return std::nullopt;
    }
    return std::pair{static_cast<float>(*x), static_cast<float>(*y)};
}

std::optional<std::pair<float, float>> cell_at(uintptr_t at) {
    const auto x = read<std::int32_t>(at);
    const auto y = read<std::int32_t>(at + 4);
    if (!x || !y) {
        return std::nullopt;
    }
    return std::pair{static_cast<float>(*x), static_cast<float>(*y)};
}

// Where an offset from an actor stands, as the game places it
// (maybe_Positioned::place_offset): mirrored when it is flipped, scaled by
// its animation's scale when the event's type is 0
// (maybe_Positioned::place_event_offset), scaled and turned as its
// Positioned is, from its cell's centre; the cell it falls in.
std::optional<std::pair<float, float>> offset_cell(uintptr_t actor, uintptr_t event,
                                                   std::uint32_t at) {
    const uintptr_t pos = read_ptr(read_ptr(actor + o::kComponentOwner) + o::kObjectPositioned);
    const auto cell = cell_at(pos + o::kPositionedGrid);
    auto ox = read<float>(event + at);
    const auto oy = read<float>(event + at + 4);
    const auto type = read<std::int32_t>(event + o::kEventType);
    const auto flags = read<std::uint32_t>(pos + o::kPositionedFlags);
    const auto angle = read<float>(pos + o::kPositionedOrientation);
    const auto sx = read<float>(pos + o::kPositionedScale);
    const auto sy = read<float>(pos + o::kPositionedScale + 4);
    const auto sz = read<float>(pos + o::kPositionedScale + 8);
    const auto base = read<float>(read_ptr(pos + o::kPositionedType) + o::kPositionedTypeScale);
    if (actor == 0 || event == 0 || !cell || !ox || !oy || !type || !flags || !angle || !sx ||
        !sy || !sz || !base) {
        return std::nullopt;
    }
    float x = (*flags & o::kPositionedFlipped) != 0 ? -*ox : *ox;
    float y = *oy;
    if (*type == 0) {
        const uintptr_t descriptor =
            read_ptr(read_ptr(actor + o::kActorAnimationController) +
                     o::kAnimationControllerDescriptor);
        const float k =
            descriptor != 0 ? read<float>(descriptor + o::kAnimationDescriptorScale).value_or(1.0f)
                            : 1.0f;
        x *= k;
        y *= k;
    }
    x *= *sx;
    y *= *sy;
    const float k = *base * *sz;
    const float c = std::cos(*angle) * k;
    const float n = std::sin(*angle) * k;
    const float wx = (cell->first + 0.5f) * o::kWorldPerGrid + c * x - n * y;
    const float wy = (cell->second + 0.5f) * o::kWorldPerGrid + n * x + c * y;
    return std::pair{std::floor(wx / o::kWorldPerGrid), std::floor(wy / o::kWorldPerGrid)};
}

// A kind of point of a geometry row (Actions::GeometryAttackBase::CalculateCentrePosition,
// CalculateFromDirection, CalculateToDirection): 2 the owner (the centre) or
// the location / the performer (from, to), 3 and 10 the contact event's
// offset and second offset from the owner (moved as the location / the
// performer is from the owner), 4 the target cell at the start, 5 the target
// entity, 11 the owner's current action's target cell, 12 the location / the
// performer. None for another kind, or 3 and 10 without the contact event.
std::optional<std::pair<float, float>> geometry_point(uintptr_t action, uintptr_t contact,
                                                      std::int32_t kind, bool centre) {
    const auto actor_cell = [](uintptr_t actor) {
        return actor != 0 ? cell_of(read_ptr(actor + o::kComponentOwner)) : std::nullopt;
    };
    const auto location_or_performer = [&] {
        return (read<std::uint16_t>(action + o::kActionFlags).value_or(0) &
                o::kActionFlagOrigin) != 0
                   ? cell_at(action + o::kActionOrigin)
                   : actor_cell(read_ptr(action + o::kActionPerformer));
    };
    const auto from_event = [&](std::uint32_t at) -> std::optional<std::pair<float, float>> {
        const uintptr_t owner = read_ptr(action + o::kActionOwner);
        const auto point = offset_cell(owner, contact, at);
        const auto there = location_or_performer();
        const auto here = actor_cell(owner);
        if (!point || !there || !here) {
            return std::nullopt;
        }
        return std::pair{point->first + there->first - here->first,
                         point->second + there->second - here->second};
    };
    switch (kind) {
        case 2:
            return centre ? actor_cell(read_ptr(action + o::kActionOwner))
                          : location_or_performer();
        case 3:
            return from_event(o::kEventOffset);
        case 4:
            return cell_at(action + o::kGeometryStartTarget);
        case 5:
            return cell_of(read_ptr(action + o::kActionTargetEntity));
        case 10: {
            const float x = read<float>(contact + o::kEventSecondOffset).value_or(0.0f);
            const float y = read<float>(contact + o::kEventSecondOffset + 4).value_or(0.0f);
            const float z = read<float>(contact + o::kEventSecondOffset + 8).value_or(0.0f);
            if (x == 0.0f && y == 0.0f && z == 0.0f) {
                return std::nullopt;  // the game leaves the point as it was
            }
            return from_event(o::kEventSecondOffset);
        }
        case 11: {
            const uintptr_t current =
                read_ptr(read_ptr(action + o::kActionOwner) + o::kActorCurrentAction);
            return current != 0 ? cell_at(current + o::kActionTargetGrid) : std::nullopt;
        }
        case 12:
            return location_or_performer();
        default:
            return std::nullopt;
    }
}

}  // namespace

Reader::Geometry& Reader::geometry(uintptr_t entity, uintptr_t action, float distance) {
    const auto type = read<std::uint16_t>(action + o::kActionTypeKey).value_or(0);
    const auto action_id = read<std::uint16_t>(action + o::kActionId).value_or(0);
    auto [it, first] = geometry_.try_emplace(action);
    Geometry& g = it->second;
    g.seen = true;
    if (!first && g.type == type && g.action_id == action_id) {
        return g;
    }
    g = Geometry{};
    g.seen = true;
    g.type = type;
    g.action_id = action_id;
    std::string why;
    const GeometrySites* sites = geometry_sites(&why);
    const uintptr_t row = read_ptr(action + o::kGeometryAttackRow);
    const auto shape = read<std::int32_t>(row + o::kGeometryRowShape);
    if (sites == nullptr) {
        log_skipped(entity, action, "the geometry getters are not found", distance);
        return g;
    }
    if (!shape || (*shape != 1 && *shape != 2 && *shape != 3)) {
        log_skipped(entity, action,
                    std::format("geometry shape {} not drawn", shape.value_or(-1)).c_str(),
                    distance);
        return g;
    }
    const float radius = reinterpret_cast<GeometryRadiusFn>(sites->radius)(action, 0);
    Pattern& p = g.pattern;
    p.length = radius * o::kWorldPerGrid;
    if (*shape == 1) {
        p.shape = PatternShape::Circle;
    } else if (*shape == 2) {
        p.shape = PatternShape::Cone;
        p.angle = reinterpret_cast<GeometrySizeFn>(sites->cone_angle)(action);
    } else {
        p.shape = PatternShape::Rectangle;
        const float length = reinterpret_cast<GeometrySizeFn>(sites->length)(action);
        p.length = (length != 0.0f ? length : radius) * o::kWorldPerGrid;
        p.width = reinterpret_cast<GeometrySizeFn>(sites->width)(action) * o::kWorldPerGrid;
    }
    g.shaped = p.length > 0.0f;
    // Once an area per skill: what was read (to check on screen).
    g.skill = skill_of(action);
    const std::string& skill = g.skill;
    const bool clone = read<std::uint8_t>(action + o::kGeometryCloneDelayed).value_or(0) == 1;
    if (logged_skips_.insert(std::format("geometry|{}|{}", skill, clone)).second) {
        auto e = events().event("geometry");
        e.add("granted_effect", skill).add("path", object_path(entity)).add("clone", clone);
        e.add("shape", *shape).add("radius", radius);
        e.add("length", p.length / o::kWorldPerGrid);
        e.add("width", p.width / o::kWorldPerGrid).add("angle", p.angle);
        e.add("centre", read<std::int32_t>(row + o::kGeometryRowCentre).value_or(-1));
        e.add("from", read<std::int32_t>(row + o::kGeometryRowFrom).value_or(-1));
        e.add("to", read<std::int32_t>(row + o::kGeometryRowTo).value_or(-1));
        e.add("random_offset", read<std::int32_t>(row + o::kGeometryRowRandomOffset).value_or(-1));
        e.add("rotation", read<std::int32_t>(row + o::kGeometryRowRotation).value_or(-1));
        e.add("distance", distance);
        events().write(std::move(e));
    }
    return g;
}

bool Reader::place_geometry(uintptr_t entity, uintptr_t action, uintptr_t contact, float distance,
                            Attack* a) {
    const uintptr_t row = read_ptr(action + o::kGeometryAttackRow);
    const auto kind = [&](std::uint32_t at) { return read<std::int32_t>(row + at).value_or(-1); };
    const std::int32_t centre_kind = kind(o::kGeometryRowCentre);
    const auto centre = geometry_point(action, contact, centre_kind, true);
    if (!centre) {
        log_skipped(entity, action,
                    std::format("geometry centre kind {} not read", centre_kind).c_str(), distance);
        return false;
    }
    float dx = 1.0f, dy = 0.0f;
    if (a->pattern.shape != PatternShape::Circle) {
        const std::int32_t from_kind = kind(o::kGeometryRowFrom);
        const std::int32_t to_kind = kind(o::kGeometryRowTo);
        const auto from = geometry_point(action, contact, from_kind, false);
        const auto to = geometry_point(action, contact, to_kind, false);
        const float len =
            from && to ? std::hypot(to->first - from->first, to->second - from->second) : 0.0f;
        if (len <= 0.0f) {
            // Zero: the game points it the performer's way (not read).
            log_skipped(entity, action,
                        std::format("geometry direction kinds {} -> {} not read", from_kind,
                                    to_kind)
                            .c_str(),
                        distance);
            return false;
        }
        dx = (to->first - from->first) / len;
        dy = (to->second - from->second) / len;
    }
    a->x = centre->first;
    a->y = centre->second;
    a->aim_x = a->x + dx;
    a->aim_y = a->y + dy;
    return true;
}

// A delayed geometry hit (docs/game/monsters.md "Geometry attacks"): the
// clone waits, then hits through its hit period; where, as its target data
// says: a circle about its origin, a cone or a rectangle from it along its
// direction.
void Reader::read_detached(uintptr_t entity, std::uint32_t id, float distance, double now) {
    const uintptr_t actor = index_.find(entity, "Actor");
    if (actor == 0) {
        return;
    }
    for (const uintptr_t action : ptr_vector(actor + o::kActorDetachedActions, 64)) {
        const auto type = read<std::uint16_t>(action + o::kActionTypeKey).value_or(0);
        if (action == 0 || (type != o::kActionTypeGeometryAttack &&
                            type != o::kActionTypeGeometrySpell) ||
            read<std::uint8_t>(action + o::kGeometryCloneDelayed).value_or(0) != 1) {
            if (action != 0) {
                log_skipped(entity, action, "detached, not a delayed geometry hit", distance);
            }
            continue;
        }
        const auto wait = read<float>(action + o::kGeometryCloneWait);
        const auto hitting = read<float>(action + o::kGeometryCloneHitting);
        const uintptr_t target = action + o::kGeometryCloneTarget;
        const auto origin = cell_at(target);
        const auto dx = read<float>(target + o::kTargetDataDirection);
        const auto dy = read<float>(target + o::kTargetDataDirection + 4);
        if (!wait || !hitting || !origin || !dx || !dy || (*wait <= 0.0f && *hitting <= 0.0f)) {
            continue;
        }
        Geometry& g = geometry(entity, action, distance);
        if (g.wait < 0.0f) {
            g.wait = *wait;
        }
        if (!g.shaped) {
            continue;
        }
        Attack a;
        a.id = id;
        a.source = action;
        a.x = origin->first;
        a.y = origin->second;
        a.aim_x = a.x + *dx;
        a.aim_y = a.y + *dy;
        a.hit_at = now + std::max(*wait, 0.0f);
        a.hits_until = a.hit_at + std::max(*hitting, 0.0f);
        a.wind_up = g.wait;
        a.shaped = true;
        a.pattern = g.pattern;
        a.skill = g.skill;
        if (damage_.loaded()) {
            a.damage = damage_.hit(action);
        }
        scene_.attacks.push_back(a);
    }
}

// A monster's current action, when it is an attack that has not hit yet
// (docs/game/monsters.md "When: time until contact"): the time to its
// animation's contact event (0xFBBD before "contact", as the game's
// Action::get_time_until_contact), else to its first melee damage pattern's
// window (a fraction of the animation; "Melee"), else to the next of its
// named events that run scripted handlers ("Scripted events").
Reader::AttackRead Reader::read_attack(uintptr_t entity, float distance, Attack* out) {
    const uintptr_t actor = index_.find(entity, "Actor");
    const uintptr_t action = read_ptr(actor + o::kActorCurrentAction);
    if (action == 0 ||
        read<std::uint16_t>(action + o::kActionTypeKey).value_or(0) == o::kActionTypeMove ||
        (read<std::uint16_t>(action + o::kActionFlags).value_or(0) & o::kActionFlagEnded) != 0) {
        return AttackRead::Idle;
    }
    const uintptr_t ac = read_ptr(actor + o::kActorAnimationController);
    const uintptr_t track = ac + o::kAnimationControllerTrack;
    const uintptr_t meta = read_ptr(track + o::kTrackMeta);
    const auto index = read<std::int32_t>(track + o::kTrackIndex);
    const auto pos = read<float>(track + o::kTrackPosition);
    const auto speed = read<float>(track + o::kTrackSpeed);
    const auto start = read<float>(track + o::kTrackStart);
    const auto end = read<float>(track + o::kTrackEnd);
    const auto global = read<float>(ac + o::kAnimationControllerSpeed);
    const auto as_one = read<std::uint8_t>(ac + o::kAnimationControllerGlobalAsOne);
    if (ac == 0 || meta == 0 || !index || *index < 0 || !pos || !speed || !start || !end ||
        !global || !as_one) {
        return AttackRead::NoAnimation;
    }
    const float rate = *speed * (*as_one != 0 && *global != 0.0f ? 1.0f : *global);
    if (!(rate > 0.0f)) {
        return AttackRead::Idle;  // paused
    }

    // The contact event of this animation, and its other named events.
    float contact = -1.0f;
    float contact_alt = -1.0f;
    uintptr_t contact_event = 0;  // "contact": what OnContact receives
    std::vector<std::pair<float, std::string>> named;  // by time
    const uintptr_t outer = read_ptr(meta + o::kMetaEvents);
    const uintptr_t outer_end = read_ptr(meta + o::kMetaEvents + 8);
    const auto idx = static_cast<uintptr_t>(*index);
    if (outer != 0 && outer_end > outer && idx < (outer_end - outer) / 24) {
        const uintptr_t b = read_ptr(outer + 24 * idx);
        const uintptr_t e = read_ptr(outer + 24 * idx + 8);
        for (uintptr_t p = b; b != 0 && p < e && (p - b) / 8 < kMaxEvents; p += 8) {
            const uintptr_t ev = read_ptr(p);
            const auto hash = read<std::uint16_t>(ev + o::kEventHash).value_or(0);
            const float time = read<float>(ev + o::kEventTime).value_or(-1.0f);
            if (hash == o::kEventContactAlt && contact_alt < 0.0f) {
                contact_alt = time;
            } else if (hash == o::kEventContact && contact < 0.0f) {
                contact = time;
                contact_event = ev;
            } else if (hash != o::kEventContact && hash != o::kEventContactAlt) {
                if (auto name = read_std_string(ev + o::kEventName); name && !name->empty()) {
                    named.emplace_back(time, std::move(*name));
                }
            }
        }
    }
    contact = contact_alt >= 0.0f ? contact_alt : contact;

    // Else its first melee damage pattern (the earliest window).
    if (contact < 0.0f) {
        const uintptr_t b = read_ptr(meta + o::kMetaMelee);
        const uintptr_t e = read_ptr(meta + o::kMetaMelee + 8);
        for (uintptr_t p = b; b != 0 && p < e && (p - b) / o::kMeleeEntrySize < kMaxEvents;
             p += o::kMeleeEntrySize) {
            if (read<std::int32_t>(p).value_or(-1) != *index) {
                continue;
            }
            const uintptr_t pb = read_ptr(p + o::kMeleePatterns);
            const uintptr_t pe = read_ptr(p + o::kMeleePatterns + 8);
            float first = 2.0f;
            for (uintptr_t d = pb; pb != 0 && d < pe && (d - pb) / o::kDamagePatternSize < 16;
                 d += o::kDamagePatternSize) {
                const uintptr_t keys = read_ptr(d + o::kPatternKeyFrames);
                const auto from = read<float>(keys);
                const auto shape = read<std::uint32_t>(d + o::kPatternShape);
                if (keys == 0 || !from || *from >= first || !shape || *shape > 4) {
                    continue;
                }
                first = *from;
                out->pattern.shape = static_cast<PatternShape>(*shape);
                out->pattern.width = read<float>(d + o::kPatternWidth).value_or(0.0f);
                out->pattern.length = read<float>(d + o::kPatternLength).value_or(0.0f);
                out->pattern.angle = read<float>(d + o::kPatternAngle).value_or(0.0f);
            }
            if (first <= 1.0f) {
                contact = first * (*end - *start);
                out->shaped = true;
            }
            break;
        }
    }

    // Else the next of its events that run scripted handlers: a wind-up
    // whose hits are other actions its handlers start ("Scripted events").
    float since = 0.0f;  // the scripted event before it, track seconds
    if (contact < 0.0f && !named.empty()) {
        bool scripted = false;
        std::vector<bool> handled;
        for (const auto& [time, name] : named) {
            handled.push_back(has_event_handler(action, name));
            if (!handled.back() || contact >= 0.0f) {
                continue;
            }
            scripted = true;
            if (time > *pos) {
                contact = time;
            } else {
                since = time;
            }
        }
        log_scripted(entity, action, named, handled, distance);
        if (contact < 0.0f && scripted) {
            return AttackRead::Past;
        }
    }
    if (contact < 0.0f) {
        return AttackRead::NoContact;
    }
    if (contact <= *pos) {
        return AttackRead::Past;
    }

    out->hit_at = now_s() + (contact - *pos) / rate;
    out->wind_up = (contact - since) / rate;
    // A melee swing (only melee actions have damage patterns) hits from
    // where and towards what its swing was set as it started, not towards
    // where its target has gone since ("Melee").
    if (out->shaped) {
        const uintptr_t swing = read_ptr(action + o::kMeleeActionSwing);
        const auto origin = swing != 0 ? cell_at(swing + o::kSwingOrigin) : std::nullopt;
        const auto dir = swing != 0 ? cell_at(swing + o::kSwingDirection) : std::nullopt;
        if (!origin || !dir || (dir->first == 0.0f && dir->second == 0.0f)) {
            return AttackRead::NoSwing;
        }
        out->x = origin->first;
        out->y = origin->second;
        out->aim_x = out->x + dir->first;
        out->aim_y = out->y + dir->second;
        return AttackRead::Drawn;
    }
    const auto at = grid_of(entity);
    if (!at) {
        return AttackRead::Idle;
    }
    out->x = at->first;
    out->y = at->second;
    const uintptr_t target = read_ptr(action + o::kActionTargetEntity);
    if (const auto aim = target != 0 ? grid_of(target) : std::nullopt) {
        out->aim_x = aim->first;
        out->aim_y = aim->second;
    } else {
        out->aim_x = static_cast<float>(read<std::int32_t>(action + o::kActionTargetGrid).value_or(0));
        out->aim_y =
            static_cast<float>(read<std::int32_t>(action + o::kActionTargetGrid + 4).value_or(0));
    }
    // A geometry spell being cast: its shape where it will land, else the
    // line to its aim.
    const auto type = read<std::uint16_t>(action + o::kActionTypeKey).value_or(0);
    if (type == o::kActionTypeGeometryAttack || type == o::kActionTypeGeometrySpell) {
        const Geometry& g = geometry(entity, action, distance);
        if (g.shaped) {
            Attack placed = *out;
            placed.pattern = g.pattern;
            if (place_geometry(entity, action, contact_event, distance, &placed)) {
                placed.shaped = true;
                *out = placed;
            }
        }
    }
    return AttackRead::Drawn;
}

// Its velocity is taken between the positions it moved to (the game moves it
// on its own ticks: a frame where it did not move says nothing). The first
// of each type an area is logged with its movement segment's speed, length
// and time (maybe_movement_start_segment), to check against the measured
// speed.
void Reader::read_projectiles(uintptr_t world, int player_team, double now) {
    scene_.projectiles.clear();
    std::vector<std::pair<std::uint32_t, uintptr_t>> nodes;
    if (!map_values(world + o::kWorldEntityManager + o::kEntityMapA, 100000, &nodes)) {
        return;
    }
    for (const auto& [id, entity] : nodes) {
        if (index_.find(entity, "Projectile") == 0 || team_of(entity) == player_team) {
            continue;
        }
        const uintptr_t pos = read_ptr(entity + o::kObjectPositioned);
        const auto wx = read<float>(pos + o::kPositionedWorld);
        const auto wy = read<float>(pos + o::kPositionedWorld + 4);
        const auto size = read<std::int8_t>(pos + o::kPositionedSize);
        if (!wx || !wy || !size) {
            continue;
        }
        const float x = *wx / o::kWorldPerGrid;
        const float y = *wy / o::kWorldPerGrid;
        auto [it, first] = flights_.try_emplace(id);
        Flight& f = it->second;
        f.seen = true;
        if (first) {
            f.x = x;
            f.y = y;
            f.at = now;
            continue;
        }
        if (x != f.x || y != f.y) {
            const auto dt = static_cast<float>(now - f.at);
            if (dt > 0.0f) {
                f.vx = (x - f.x) / dt;
                f.vy = (y - f.y) / dt;
                ++f.moves;
            }
            f.x = x;
            f.y = y;
            f.at = now;
        }
        if (f.moves < 2) {
            continue;  // the first move's time is from when it was first seen
        }
        scene_.projectiles.push_back({id, x, y, f.vx, f.vy, static_cast<float>(*size)});
        if (f.moves == 8) {
            std::string path = object_path(entity);
            if (logged_skips_.insert("projectile|" + path).second) {
                const uintptr_t seg = pos + o::kPositionedMover;
                auto e = events().event("projectile");
                e.add("path", path).add("size", static_cast<std::int32_t>(*size));
                e.add("speed_measured", std::hypot(f.vx, f.vy));
                e.add("segment_speed", read<float>(seg + o::kMoverSpeed).value_or(-1.0f));
                e.add("segment_length", read<float>(seg + o::kMoverLength).value_or(-1.0f));
                e.add("segment_time", read<float>(seg + o::kMoverTime).value_or(-1.0f));
                e.add("segment_elapsed", read<float>(seg + o::kMoverElapsed).value_or(-1.0f));
                e.add("x", x).add("y", y).add("vx", f.vx).add("vy", f.vy);
                e.add("destination_x",
                      read<std::int32_t>(pos + o::kPositionedDestination).value_or(-1));
                e.add("destination_y",
                      read<std::int32_t>(pos + o::kPositionedDestination + 4).value_or(-1));
                events().write(std::move(e));
            }
        }
    }
    for (auto it = flights_.begin(); it != flights_.end();) {
        it = it->second.seen ? std::next(it) : flights_.erase(it);
    }
    for (auto& [_, f] : flights_) {
        f.seen = false;
    }
}

void Reader::read_damage(uintptr_t player, double now) {
    const uintptr_t stats = read_ptr(index_.find(player, "Stats") + o::kStatsContainer);
    if (!damage_tried_ && stats != 0) {
        damage_tried_ = true;
        std::string why;
        if (!damage_.load(stats, &why)) {
            auto e = events().event("damage");
            e.add("ok", false).add("why", why);
            events().write(std::move(e));
        }
    }
    if (!damage_.loaded()) {
        return;
    }
    damage_.read_player(stats);
    // The attacks whose hit could reach the player: a shape about as far as
    // its length, else a line aimed within a few cells.
    for (const Attack& a : scene_.attacks) {
        const float reach = a.shaped ? a.pattern.length / o::kWorldPerGrid + 4.0f : 4.0f;
        const float fx = a.shaped ? a.x : a.aim_x;
        const float fy = a.shaped ? a.y : a.aim_y;
        if (std::hypot(fx - scene_.player_x, fy - scene_.player_y) > reach) {
            continue;
        }
        Landing& l = landing_[std::format("{}|{}", a.id, a.skill)];
        if (l.hits.empty() || a.hit_at < l.attack.hit_at) {
            const double until = l.until;
            l.attack = a;
            l.until = until;
        }
        l.hits.insert(a.source);
        l.until = std::max(l.until, a.hits_until + (a.damage.projectile ? 1.5 : 0.3));
    }
    const uintptr_t life = index_.find(player, "Life");
    const auto hp = read<std::int32_t>(life + o::kLifeLife + o::kPoolCurrent);
    const auto es = read<std::int32_t>(life + o::kLifeEs + o::kPoolCurrent);
    if (!hp || !es) {
        return;
    }
    const int pool = *hp + *es;
    const int lost = last_pool_ >= 0 ? std::max(last_pool_ - pool, 0) : 0;
    last_pool_ = pool;
    int open = 0;
    for (const auto& [_, l] : landing_) {
        open += now >= l.attack.hit_at - 0.05 && now <= l.until ? 1 : 0;
    }
    for (auto it = landing_.begin(); it != landing_.end();) {
        Landing& l = it->second;
        if (now >= l.attack.hit_at - 0.05 && now <= l.until) {
            l.lost += lost;
            l.others = std::max(l.others, open - 1);
        }
        if (now <= l.until) {
            ++it;
            continue;
        }
        const Attack& a = l.attack;
        auto e = events().event("hit_taken");
        e.add("skill", a.skill).add("hits", static_cast<std::uint64_t>(l.hits.size()));
        e.add("lost", l.lost).add("others", l.others);
        e.add("known", a.damage.known);
        if (!a.damage.known) {
            e.add("why", a.damage.why);
        }
        if (a.damage.known || a.damage.most > 0.0f) {
            e.add("least", a.damage.least).add("expected", a.damage.expected);
            e.add("most", a.damage.most).add("hit_chance", a.damage.hit_chance);
        }
        if (!a.damage.basis.empty()) {
            e.add("basis", a.damage.basis);
        }
        e.add("projectile", a.damage.projectile).add("shaped", a.shaped);
        e.add("life", *hp).add("energy_shield", *es);
        events().write(std::move(e));
        it = landing_.erase(it);
    }
}

// How far from the player the game stopped holding marks (alive) in the area
// left: the distance kHeldWithin stands for.
void Reader::log_marks_left() {
    if (left_at_.empty()) {
        return;
    }
    std::ranges::sort(left_at_);
    const auto at = [&](double q) {
        return left_at_[static_cast<std::size_t>(q * static_cast<double>(left_at_.size() - 1))];
    };
    auto e = events().event("marks_left");
    e.add("area", scene_.area_id).add("count", static_cast<std::uint64_t>(left_at_.size()));
    e.add("min", at(0.0)).add("p10", at(0.1)).add("median", at(0.5)).add("max", at(1.0));
    events().write(std::move(e));
    left_at_.clear();
}

void Reader::log_action(uintptr_t player) {
    const uintptr_t actor = index_.find(player, "Actor");
    const uintptr_t action = read_ptr(actor + o::kActorCurrentAction);
    const std::uint16_t type =
        action != 0 ? read<std::uint16_t>(action + o::kActionTypeKey).value_or(0) : 0;
    if (action == last_action_ && type == last_type_) {
        return;
    }
    last_action_ = action;
    last_type_ = type;
    auto e = events().event("action");
    e.add("idle", action == 0);
    if (action != 0) {
        e.hex("type", type).hex("vt", vt_rva(action));
        e.hex("state_flags", read<std::uint32_t>(actor + o::kActorStateFlags).value_or(0));
    }
    events().write(std::move(e));
}

}  // namespace poe2::game
