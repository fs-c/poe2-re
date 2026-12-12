#include "game/scene.hpp"

#include "base/event_log.hpp"
#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"

#include <algorithm>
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

// At most this many animation events or melee entries are looked through.
constexpr std::uint64_t kMaxEvents = 256;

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
    log_action(r.player);
    if (const double t = now_s(); t - marks_at_ >= kMarksEvery) {
        marks_at_ = t;
        read_marks(r.world, r.player);
    }
    read_attacks();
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

// The attacks of the hostile monsters held near the player, as they are
// this frame.
void Reader::read_attacks() {
    scene_.attacks.clear();
    for (const auto& [id, k] : known_) {
        if (!k.held || k.entity == 0 || k.mark.kind != MarkKind::Monster || !k.mark.active ||
            std::hypot(k.mark.x - scene_.player_x, k.mark.y - scene_.player_y) > kAttacksWithin ||
            read<std::uint32_t>(k.entity + o::kObjectId).value_or(0) != id) {
            continue;
        }
        Attack a;
        if (read_attack(k.entity, &a)) {
            a.id = id;
            scene_.attacks.push_back(a);
        }
    }
}

// A monster's current action, when it is an attack that has not hit yet
// (docs/game/monsters.md "When: time until contact"): the time to its
// animation's contact event (0xFBBD before "contact", as the game's
// Action::get_time_until_contact), else to its first melee damage pattern's
// window (a fraction of the animation; "Melee").
bool Reader::read_attack(uintptr_t entity, Attack* out) {
    const uintptr_t actor = index_.find(entity, "Actor");
    const uintptr_t action = read_ptr(actor + o::kActorCurrentAction);
    if (action == 0 ||
        read<std::uint16_t>(action + o::kActionTypeKey).value_or(0) == o::kActionTypeMove ||
        (read<std::uint16_t>(action + o::kActionFlags).value_or(0) & o::kActionFlagEnded) != 0) {
        return false;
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
        return false;
    }
    const float rate = *speed * (*as_one != 0 && *global != 0.0f ? 1.0f : *global);
    if (!(rate > 0.0f)) {
        return false;
    }

    // The contact event of this animation.
    float contact = -1.0f;
    float contact_alt = -1.0f;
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
                out->melee = true;
            }
            break;
        }
    }
    if (contact < 0.0f || contact <= *pos) {
        return false;
    }

    const auto at = grid_of(entity);
    if (!at) {
        return false;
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
    out->hit_at = now_s() + (contact - *pos) / rate;
    out->wind_up = contact / rate;
    return true;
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
