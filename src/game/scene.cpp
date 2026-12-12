#include "game/scene.hpp"

#include "base/event_log.hpp"
#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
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

}  // namespace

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
        s.marks.clear();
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
    probe_.update(index_, r.world, r.player);
    if (const double t = now_s(); t - marks_at_ >= kMarksEvery) {
        marks_at_ = t;
        read_marks(r.world, r.player);
    }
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
    const auto team_of = [](uintptr_t entity) {
        return read<std::uint16_t>(read_ptr(entity + o::kObjectPositioned) + o::kPositionedTeam)
                   .value_or(0) &
               0x7FFF;
    };
    const int player_team = team_of(player);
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
            } else if (index_.find(entity, "Player") != 0) {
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
            known_[id] = Known{std::move(m), now, true};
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
