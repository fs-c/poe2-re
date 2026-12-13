#include "game/capture.hpp"

#include "base/event_log.hpp"
#include "game/access.hpp"
#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"
#include "game/pattern.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

// What the checks found, for the ones after them. 0: not found.
struct Found {
    uintptr_t the_game = 0;
    uintptr_t in_game = 0;
    uintptr_t world = 0;  // InGameState's
    uintptr_t camera_controller = 0;
    uintptr_t ui_root = 0;
    uintptr_t game_session = 0;
    uintptr_t instance_session = 0;               // the first local player's
    uintptr_t player = 0;                         // its entity
    std::map<std::string, uintptr_t> components;  // the player's, by name
    std::int32_t grid_x = 0, grid_y = 0;
    float world_x = 0, world_y = 0;
    bool has_position = false;
};

struct Tally {
    int checks = 0;
    int failed = 0;
};

// One check: `body(e, why)` adds what it read to the event and says whether
// it matched; `why` says what did not.
template <typename Body>
void check(Tally& t, const char* what, Body&& body) {
    auto e = events().event("capture");
    e.add("what", what);
    std::string why;
    const bool ok = body(e, why);
    e.add("ok", ok);
    if (!ok) {
        e.add("why", why.empty() ? std::string("?") : why);
    }
    events().write(std::move(e));
    ++t.checks;
    t.failed += ok ? 0 : 1;
}

bool need(uintptr_t v, const char* what, std::string& why) {
    if (v == 0) {
        why = std::string("needs ") + what;
    }
    return v != 0;
}

// Adds `<key>_vt` and says whether it is `expected`.
bool vt_is(Event& e, const char* key, uintptr_t object, std::uint32_t expected) {
    const std::uint32_t r = vt_rva(object);
    e.hex(std::string(key) + "_vt", r);
    return r == expected;
}

// A number for JSON: null when it is not finite.
std::string num(double v, int decimals = 1) {
    return std::isfinite(v) ? std::format("{:.{}f}", v, decimals) : std::string("null");
}

std::string json_quoted(std::string_view s) {
    std::string out;
    json_string(out, s);
    return out;
}

void globals(Tally& t, uintptr_t* the_game, uintptr_t* session_holder) {
    check(t, "globals", [&](Event& e, std::string& why) {
        const Globals* g = game::globals(&why);
        if (g == nullptr) {
            return false;
        }
        e.hex("g_the_game_site", rva(g->the_game_site)).hex("g_the_game", rva(g->the_game));
        e.hex("g_session_holder_site", rva(g->session_holder_site));
        e.hex("g_session_holder", rva(g->session_holder));
        *the_game = read_ptr(g->the_game);
        *session_holder = read_ptr(g->session_holder);
        if (*the_game == 0) {
            why += "g_the_game is null; ";
        }
        if (*session_holder == 0) {
            why += "g_session_holder is null; ";
        }
        return *the_game != 0 && *session_holder != 0;
    });
}

void the_game(Tally& t, Found& f) {
    check(t, "the_game", [&](Event& e, std::string& why) {
        if (!need(f.the_game, "g_the_game", why)) {
            return false;
        }
        const bool vt = vt_is(e, "the_game", f.the_game, o::kVtTheGame);
        const auto stack = ptr_vector(f.the_game + o::kTheGameStackBegin, 64);
        // shared_ptr pairs: every other pointer is a state.
        std::string states = "[";
        for (std::size_t i = 0; i < stack.size(); i += 2) {
            const auto id = read<std::uint8_t>(stack[i] + o::kGameStateId);
            states += (i ? "," : "") + std::string("{\"id\":") + std::to_string(id.value_or(255)) +
                      ",\"vt\":" + json_quoted(std::format("0x{:x}", vt_rva(stack[i]))) + "}";
        }
        e.raw("stack", states + "]");
        std::string slots = "[";
        for (std::uint32_t i = 0; i < o::kTheGameSlotCount; ++i) {
            const uintptr_t s = read_ptr(f.the_game + o::kTheGameSlots + i * o::kSharedPtrSize);
            slots += (i ? "," : "") +
                     (s == 0 ? std::string("null") : json_quoted(std::format("0x{:x}", vt_rva(s))));
        }
        e.raw("slot_vts", slots + "]");
        f.in_game = read_ptr(f.the_game + o::kTheGameInGameState);
        const bool igs = vt_is(e, "in_game_state", f.in_game, o::kVtInGameState);
        if (!vt) {
            why += "TheGame's vtable; ";
        }
        if (!igs) {
            why += "slot 4 is not the InGameState vtable; ";
        }
        return vt && igs;
    });
}

void in_game_state(Tally& t, Found& f) {
    check(t, "in_game_state", [&](Event& e, std::string& why) {
        if (!need(f.in_game, "the InGameState", why)) {
            return false;
        }
        f.world = read_ptr(f.in_game + o::kInGameWorld);
        const bool world = vt_is(e, "world", f.world, o::kVtClientGameWorld);
        e.hex("world_loading", read_ptr(f.in_game + o::kInGameWorldLoading));
        f.ui_root = read_ptr(f.in_game + o::kInGameUiRoot);
        e.hex("ui_root_vt", vt_rva(f.ui_root));
        e.add("ui_root_valid",
              read<std::uint8_t>(f.in_game + o::kInGameUiRootValid).value_or(0) != 0);
        f.camera_controller = read_ptr(f.in_game + o::kInGameCameraController);
        const bool cam_world = read_ptr(f.camera_controller + o::kControllerWorld) == f.world;
        e.add("camera_controller_world_is_world", cam_world);
        e.add("paused", read<std::uint8_t>(f.world + o::kWorldPaused).value_or(0));
        if (!world) {
            why += "+0x290 is not a ClientGameWorld; ";
        }
        if (!cam_world) {
            why += "the camera controller's world is another; ";
        }
        return world && cam_world;
    });
}

void sessions(Tally& t, Found& f, uintptr_t holder) {
    check(t, "sessions", [&](Event& e, std::string& why) {
        if (!need(holder, "g_session_holder", why)) {
            return false;
        }
        f.game_session = read_ptr(holder + o::kSessionHolderGameSession);
        const bool gs = vt_is(e, "game_session", f.game_session, o::kVtGameSession);
        const auto instances = ptr_vector(f.game_session + o::kGameSessionInstanceSessions, 16);
        e.add("instance_sessions", std::uint64_t{instances.size()});
        f.instance_session = instances.empty() ? 0 : instances[0];
        // The open question (README): the world the session ticks against
        // the one the in-game state holds.
        const uintptr_t tick_world = read_ptr(f.game_session + o::kGameSessionWorld);
        e.hex("tick_world_vt", vt_rva(tick_world));
        e.add("tick_world_is_in_game_world", tick_world != 0 && tick_world == f.world);
        e.add("tick_world_paused", read<std::uint8_t>(tick_world + o::kWorldPaused).value_or(0));
        const uintptr_t actor = read_ptr(f.instance_session + o::kInstanceSessionActor);
        const uintptr_t player_comp = read_ptr(f.instance_session + o::kInstanceSessionPlayer);
        f.player = read_ptr(actor + o::kComponentOwner);
        e.hex("actor_vt", vt_rva(actor));
        e.hex("player_component_vt", vt_rva(player_comp));
        const bool same_owner =
            f.player != 0 && read_ptr(player_comp + o::kComponentOwner) == f.player;
        e.add("player_component_owner_is_actor_owner", same_owner);
        if (!gs) {
            why += "the game session's vtable; ";
        }
        if (f.player == 0) {
            why += "no local actor; ";
        }
        return gs && f.player != 0 && same_owner;
    });
}

void local_player(Tally& t, Found& f) {
    check(t, "local_player", [&](Event& e, std::string& why) {
        if (!need(f.world, "the world", why) || !need(f.player, "the session's player", why)) {
            return false;
        }
        const auto players = ptr_vector(f.world + o::kWorldLocalPlayers, 16);
        e.add("world_local_players", std::uint64_t{players.size()});
        const bool listed = std::find(players.begin(), players.end(), f.player) != players.end();
        e.add("session_player_in_world_list", listed);
        e.add("world_0x670_is_player", read_ptr(f.world + o::kWorldLocalPlayer) == f.player);
        const bool vt = vt_is(e, "entity", f.player, o::kVtGameObject);
        e.add("id", read<std::uint32_t>(f.player + o::kObjectId).value_or(0));
        e.add("flags", read<std::uint8_t>(f.player + o::kObjectFlags).value_or(0));
        e.add("path", object_path(f.player));
        const bool in_world = read_ptr(f.player + o::kObjectWorld) == f.world;
        e.add("entity_world_is_world", in_world);
        if (!vt) {
            why += "not a GameObject vtable; ";
        }
        if (!listed) {
            why += "not in world+0x5D0; ";
        }
        if (!in_world) {
            why += "its world is another; ";
        }
        return vt && listed && in_world;
    });
}

void components(Tally& t, Found& f) {
    check(t, "components", [&](Event& e, std::string& why) {
        if (!need(f.player, "the player", why)) {
            return false;
        }
        const auto comps = game::components(f.player);
        if (!comps) {
            why = "the type's component index is unreadable, or out of range";
            return false;
        }
        std::string list = "[";
        int bad_owner = 0;
        for (const auto& [name, c] : *comps) {
            f.components[name] = c;
            bad_owner += read_ptr(c + o::kComponentOwner) == f.player ? 0 : 1;
            list += (list.size() > 1 ? "," : "") + json_quoted(name);
        }
        e.raw("names", list + "]");
        e.add("count", std::uint64_t{f.components.size()});
        e.add("owner_mismatches", bad_owner);
        if (bad_owner != 0) {
            why = "components whose owner is not the player";
        }
        return bad_owner == 0 && !f.components.empty();
    });
}

uintptr_t component(const Found& f, const char* name, std::string& why) {
    const auto it = f.components.find(name);
    if (it == f.components.end() || it->second == 0) {
        why = std::string("no ") + name + " component";
        return 0;
    }
    return it->second;
}

void life(Tally& t, const Found& f) {
    check(t, "life", [&](Event& e, std::string& why) {
        const uintptr_t c = component(f, "Life", why);
        if (c == 0) {
            return false;
        }
        const bool vt = vt_is(e, "life", c, o::kVtLife);
        const std::pair<const char*, std::uint32_t> pools[] = {
            {"life", o::kLifeLife},
            {"mana", o::kLifeMana},
            {"es", o::kLifeEs},
            {"unknown_298", o::kLifeUnknownA},
            {"unknown_2e0", o::kLifeUnknownB},
            {"ward", o::kLifeWard},
            {"divinity", o::kLifeDivinity},
        };
        bool sane = true;
        for (const auto& [name, at] : pools) {
            const auto max = read<std::int32_t>(c + at + o::kPoolMax);
            const auto cur = read<std::int32_t>(c + at + o::kPoolCurrent);
            e.raw(name, std::format("{{\"cur\":{},\"max\":{},\"res_flat\":{},\"res_"
                                    "pct\":{},\"vt\":\"0x{:x}\"}}",
                                    cur.value_or(-1), max.value_or(-1),
                                    read<std::int32_t>(c + at + o::kPoolReservedFlat).value_or(-1),
                                    read<std::int32_t>(c + at + o::kPoolReservedPct).value_or(-1),
                                    vt_rva(c + at)));
            if (std::string_view(name) == "life") {
                sane = max && cur && *max > 0 && *cur >= 0 && *cur <= *max;
            }
        }
        const uintptr_t sb = read_ptr(c + o::kLifeSpirit);
        const uintptr_t se = read_ptr(c + o::kLifeSpirit + 8);
        e.add("spirit_entries",
              se >= sb && sb != 0 ? std::uint64_t{(se - sb) / 40} : std::uint64_t{0});
        if (!vt) {
            why += "Life's vtable; ";
        }
        if (!sane) {
            why += "life is not 0 <= cur <= max; ";
        }
        return vt && sane;
    });
}

void positioned(Tally& t, Found& f) {
    check(t, "positioned", [&](Event& e, std::string& why) {
        if (!need(f.player, "the player", why)) {
            return false;
        }
        const uintptr_t c = read_ptr(f.player + o::kObjectPositioned);
        const bool cached = c != 0 && c == f.components["Positioned"];
        e.add("cached_is_component", cached);
        const auto gx = read<std::int32_t>(c + o::kPositionedGrid);
        const auto gy = read<std::int32_t>(c + o::kPositionedGrid + 4);
        const auto wx = read<float>(c + o::kPositionedWorld);
        const auto wy = read<float>(c + o::kPositionedWorld + 4);
        if (!gx || !gy || !wx || !wy) {
            why = "unreadable";
            return false;
        }
        f.grid_x = *gx;
        f.grid_y = *gy;
        f.world_x = *wx;
        f.world_y = *wy;
        f.has_position = true;
        e.add("grid_x", *gx).add("grid_y", *gy).add("world_x", *wx).add("world_y", *wy);
        e.add("terrain_height", read<std::int32_t>(c + o::kPositionedTerrainHeight).value_or(0));
        e.add("team", std::uint32_t{read<std::uint16_t>(c + o::kPositionedTeam).value_or(0)});
        // world / (250/23) - grid, in cells: up to about 1.5 live (world.md,
        // open question: is world the interpolated position?).
        const float dx = *wx / o::kWorldPerGrid - *gx;
        const float dy = *wy / o::kWorldPerGrid - *gy;
        e.raw("world_minus_grid_cells", std::format("[{},{}]", num(dx, 2), num(dy, 2)));
        const bool agrees = std::fabs(dx) <= 2.0f && std::fabs(dy) <= 2.0f;
        if (const uintptr_t r = f.components.count("Render") ? f.components.at("Render") : 0) {
            e.raw("render_z", num(read<float>(r + o::kRenderZ).value_or(NAN)));
        }
        if (!cached) {
            why += "entity+0x98 is not its Positioned; ";
        }
        if (!agrees) {
            why += "world / (250/23) is more than 2 cells from grid; ";
        }
        return cached && agrees;
    });
}

void player_and_actor(Tally& t, const Found& f) {
    check(t, "player", [&](Event& e, std::string& why) {
        const uintptr_t c = component(f, "Player", why);
        if (c == 0) {
            return false;
        }
        const bool vt = vt_is(e, "player", c, o::kVtPlayer);
        const auto name = read_wstring(c + o::kPlayerName, 64);
        const auto level = read<std::uint8_t>(c + o::kPlayerLevel);
        e.add("name", name.value_or("?"));
        e.add("level", std::uint32_t{level.value_or(0)});
        e.add("experience", read<std::uint32_t>(c + o::kPlayerExperience).value_or(0));
        const bool sane = name && !name->empty() && level && *level >= 1 && *level <= 100;
        if (!vt) {
            why += "Player's vtable; ";
        }
        if (!sane) {
            why += "no name, or level not 1..100; ";
        }
        return vt && sane;
    });
    check(t, "actor", [&](Event& e, std::string& why) {
        const uintptr_t c = component(f, "Actor", why);
        if (c == 0) {
            return false;
        }
        const uintptr_t current = read_ptr(c + o::kActorCurrentAction);
        e.add("idle", current == 0);
        if (current != 0) {
            e.hex("action_vt", vt_rva(current));
            e.hex("action_type", read<std::uint16_t>(current + o::kActionTypeKey).value_or(0));
        }
        e.add("pathing", read_ptr(c + o::kActorPathingAction) != 0);
        e.add("queued", read_ptr(c + o::kActorQueuedAction) != 0);
        e.hex("state_flags", read<std::uint32_t>(c + o::kActorStateFlags).value_or(0));
        return true;
    });
}

void buffs(Tally& t, const Found& f) {
    check(t, "buffs", [&](Event& e, std::string& why) {
        const uintptr_t c = component(f, "Buffs", why);
        if (c == 0) {
            return false;
        }
        const auto list = ptr_vector(c + o::kBuffsList, 512);
        e.add("count", std::uint64_t{list.size()});
        std::string out = "[";
        int unnamed = 0;
        for (std::size_t i = 0; i < list.size() && i < 12; ++i) {
            const uintptr_t b = list[i];
            const auto id = read_wcstr(read_ptr(read_ptr(b + o::kBuffDefinition)), 96);
            unnamed += id ? 0 : 1;
            out += (i ? "," : "") + std::format(
                                        "{{\"id\":{},\"remaining\":{},\"duration\":{},"
                                        "\"charges\":{}}}",
                                        json_quoted(id.value_or("?")),
                                        num(read<float>(b + o::kBuffRemaining).value_or(NAN), 2),
                                        num(read<float>(b + o::kBuffDuration).value_or(NAN), 2),
                                        read<std::int16_t>(b + o::kBuffCharges).value_or(-1));
        }
        e.raw("first", out + "]");
        if (unnamed != 0) {
            why = "buffs whose definition row has no Id string";
        }
        return unnamed == 0;
    });
}

void stats(Tally& t, const Found& f) {
    check(t, "stats", [&](Event& e, std::string& why) {
        const uintptr_t c = component(f, "Stats", why);
        if (c == 0) {
            return false;
        }
        const bool comp_vt = vt_is(e, "stats", c, o::kVtStatsComponent);
        // The container and its parents: each level's own stats.
        std::string levels = "[";
        std::uint64_t total = 0;
        bool known = true;
        uintptr_t container = read_ptr(c + o::kStatsContainer);
        for (int depth = 0; container != 0 && depth < 6; ++depth) {
            const std::uint32_t vt = vt_rva(container);
            std::uint32_t at = 0, size = 0, value = 0, parent = 0;
            if (vt == o::kVtStatOverlay) {
                at = o::kStatOverlayPairs, size = 8, value = 4, parent = o::kStatOverlayParent;
            } else if (vt == o::kVtStatContainer) {
                at = o::kStatEntries, size = o::kStatEntrySize, value = o::kStatEntryValue;
                parent = o::kStatParent;
            } else {
                known = false;
                levels += std::format("{}{{\"vt\":\"0x{:x}\"}}", depth ? "," : "", vt);
                break;
            }
            const uintptr_t b = read_ptr(container + at);
            const uintptr_t en = read_ptr(container + at + 8);
            const std::uint64_t n = b != 0 && en >= b ? (en - b) / size : 0;
            total += n;
            std::string first = "[";
            for (std::uint64_t i = 0; i < n && i < 8; ++i) {
                const uintptr_t p = b + i * size;
                first += (i ? "," : "") + std::format("[{},{}]", read<std::int32_t>(p).value_or(-1),
                                                      read<std::int32_t>(p + value).value_or(-1));
            }
            levels += std::format("{}{{\"vt\":\"0x{:x}\",\"stats\":{},\"first_id_value\":{}]}}",
                                  depth ? "," : "", vt, n, first);
            container = read_ptr(container + parent);
        }
        e.raw("containers", levels + "]");
        if (!comp_vt) {
            why += "the Stats component's vtable; ";
        }
        if (!known) {
            why += "a container of a class not known; ";
        }
        if (total == 0) {
            why += "no stats at any level; ";
        }
        return comp_vt && known && total != 0;
    });
}

void camera(Tally& t, const Found& f) {
    check(t, "camera", [&](Event& e, std::string& why) {
        if (!need(f.camera_controller, "the camera controller", why) || !f.has_position) {
            why = why.empty() ? "needs the player's position" : why;
            return false;
        }
        const uintptr_t cam = f.camera_controller + o::kControllerCamera;
        float m[16];
        const auto w = read<std::int32_t>(cam + o::kCameraWidth);
        const auto h = read<std::int32_t>(cam + o::kCameraHeight);
        if (!w || !h || *w <= 0 || *h <= 0 ||
            !read_bytes(cam + o::kCameraWorldToClip, m, sizeof(m))) {
            why = "unreadable";
            return false;
        }
        e.add("width", *w).add("height", *h);
        // The player's z: from its terrain height, and Render's.
        const auto th = read<std::int32_t>(read_ptr(f.player + o::kObjectPositioned) +
                                           o::kPositionedTerrainHeight);
        const float z_terrain = th ? *th * o::kWorldZPerHeight : NAN;
        float z_render = NAN;
        if (f.components.count("Render")) {
            z_render = read<float>(f.components.at("Render") + o::kRenderZ).value_or(NAN);
        }
        bool near_center = false;
        const auto project = [&](const char* key, float z) {
            if (!std::isfinite(z)) {
                return;
            }
            const float v[4] = {f.world_x, f.world_y, z, 1.0f};
            float c[4] = {};
            for (int j = 0; j < 4; ++j) {
                for (int i = 0; i < 4; ++i) {
                    c[j] += v[i] * m[i * 4 + j];
                }
            }
            const float sx = (c[0] / c[3] + 1.0f) * static_cast<float>(*w) / 2.0f;
            const float sy = (1.0f - c[1] / c[3]) * static_cast<float>(*h) / 2.0f;
            e.raw(key, std::format("{{\"z\":{},\"x\":{},\"y\":{}}}", num(z), num(sx), num(sy)));
            if (!std::isfinite(sx) || !std::isfinite(sy)) {
                return;
            }
            // The camera follows the player: within a fifth of the screen of
            // its centre.
            near_center |=
                std::fabs(sx - *w / 2.0f) < *w / 5.0f && std::fabs(sy - *h / 2.0f) < *h / 5.0f;
        };
        project("player_z_terrain", z_terrain);
        project("player_z_render", z_render);
        project("player_z_render_negated", -z_render);
        project("player_z_0", 0.0f);
        if (!near_center) {
            why = "the player does not project near the screen's centre";
        }
        return near_center;
    });
}

void tile_map(Tally& t, const Found& f) {
    check(t, "tile_map", [&](Event& e, std::string& why) {
        if (!need(f.world, "the world", why) || !f.has_position) {
            why = why.empty() ? "needs the player's position" : why;
            return false;
        }
        const uintptr_t tm = f.world + o::kWorldTileMap;
        const auto cols = read<std::int32_t>(tm + o::kTileMapCols);
        const auto rows = read<std::int32_t>(tm + o::kTileMapRows);
        const auto bpr = read<std::int32_t>(tm + o::kTileMapBytesPerRow);
        if (!cols || !rows || !bpr || *cols <= 0 || *rows <= 0 || *bpr <= 0) {
            why = "no size";
            return false;
        }
        e.add("cols", *cols).add("rows", *rows).add("bytes_per_row", *bpr);
        const bool bpr_ok = *bpr == (*cols * o::kCellsPerTile + 1) / 2;
        e.add("bytes_per_row_is_cells_over_2", bpr_ok);
        std::string layers = "[";
        int walkable_here = -1;
        for (std::uint32_t l = 0; l < o::kTileMapLayerCount; ++l) {
            const uintptr_t b = read_ptr(tm + o::kTileMapLayers + l * o::kTileMapLayerStride);
            const uintptr_t en = read_ptr(tm + o::kTileMapLayers + l * o::kTileMapLayerStride + 8);
            const std::uint64_t size = b != 0 && en >= b ? en - b : 0;
            // The player's cell: low nibble for even x.
            int v = -1;
            if (size != 0 && f.grid_x >= 0 && f.grid_y >= 0) {
                const auto byte =
                    read<std::uint8_t>(b + static_cast<uintptr_t>(f.grid_y) * *bpr + f.grid_x / 2);
                if (byte) {
                    v = f.grid_x % 2 == 0 ? (*byte & 0xF) : (*byte >> 4);
                }
            }
            if (l == 0) {
                walkable_here = v;
            }
            layers +=
                (l ? "," : "") + std::format("{{\"bytes\":{},\"rows\":{},\"at_player\":{}}}", size,
                                             size / static_cast<std::uint64_t>(*bpr), v);
        }
        e.raw("layers", layers + "]");
        if (!bpr_ok) {
            why += "bytes per row is not cells/2; ";
        }
        if (walkable_here <= 0) {
            why += "the player's cell is not walkable in layer 0; ";
        }
        return bpr_ok && walkable_here > 0;
    });
}

// What the minimap has revealed (world.md "Minimap"): InGameState's
// MinimapVisibility, its grid a tile each, as many as the tile map's; the
// player's tile explored.
void explored(Tally& t, const Found& f) {
    check(t, "explored", [&](Event& e, std::string& why) {
        if (!need(f.in_game, "the in-game state", why) || !need(f.world, "the world", why) ||
            !f.has_position) {
            why = why.empty() ? "needs the player's position" : why;
            return false;
        }
        const uintptr_t vis = read_ptr(f.in_game + o::kInGameMinimapVisibility);
        const uintptr_t grid = read_ptr(vis + o::kVisibilityGrid);
        if (!need(vis, "the minimap visibility", why) || !need(grid, "its grid", why)) {
            return false;
        }
        const auto w = read<std::int32_t>(grid + o::kVisibilityGridWidth).value_or(-1);
        const auto h = read<std::int32_t>(grid + o::kVisibilityGridHeight).value_or(-1);
        const auto cols = read<std::int32_t>(f.world + o::kWorldTileMap + o::kTileMapCols).value_or(-2);
        const auto rows = read<std::int32_t>(f.world + o::kWorldTileMap + o::kTileMapRows).value_or(-2);
        const uintptr_t begin = read_ptr(grid + o::kVisibilityGridValues);
        const uintptr_t end = read_ptr(grid + o::kVisibilityGridValues + 8);
        e.add("width", w).add("height", h).add("cols", cols).add("rows", rows);
        e.add("walkable_revealed",
              std::uint32_t{read<std::uint8_t>(vis + o::kVisibilityWalkableRevealed).value_or(255)});
        e.add("fully_revealed",
              std::uint32_t{read<std::uint8_t>(vis + o::kVisibilityFullyRevealed).value_or(255)});
        e.add("f08", read<float>(grid + 0x08).value_or(-1.0f));
        e.add("f0c", read<float>(grid + 0x0C).value_or(-1.0f));
        const bool sized = w == cols && h == rows && w > 0 && h > 0 && begin != 0 &&
                           end - begin == static_cast<uintptr_t>(w) * static_cast<uintptr_t>(h) * 4;
        if (!sized) {
            why = "the grid is not the tile map's size, or its values not width * height floats";
            return false;
        }
        std::vector<float> v(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
        if (!read_bytes(begin, v.data(), v.size() * sizeof(float))) {
            why = "its values are unreadable";
            return false;
        }
        int zero = 0, full = 0, part = 0, odd = 0;
        for (const float x : v) {
            (x == 0.0f ? zero : x == 1.0f ? full : x > 0.0f && x < 1.0f ? part : odd) += 1;
        }
        const int tx = f.grid_x / o::kCellsPerTile;
        const int ty = f.grid_y / o::kCellsPerTile;
        const float here = v[static_cast<std::size_t>(ty) * static_cast<std::size_t>(w) +
                             static_cast<std::size_t>(tx)];
        // How far explored reaches from the player, along each axis (tiles).
        std::string reach = "[";
        for (const auto [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
            int n = 0;
            for (int x = tx, y = ty; x >= 0 && y >= 0 && x < w && y < h;
                 x += dx, y += dy, ++n) {
                if (v[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                      static_cast<std::size_t>(x)] < 1.0f) {
                    break;
                }
            }
            reach += std::format("{}{}", reach.size() > 1 ? "," : "", n);
        }
        e.add("zero", zero).add("one", full).add("between", part).add("odd", odd);
        e.add("at_player", here).raw("full_reach_tiles", reach + "]");
        if (odd != 0) {
            why += "values outside 0..1; ";
        }
        if (here != 1.0f) {
            why += "the player's tile is not explored; ";
        }
        return odd == 0 && here == 1.0f;
    });
}

void entities(Tally& t, const Found& f) {
    check(t, "entities", [&](Event& e, std::string& why) {
        if (!need(f.world, "the world", why) || !f.has_position) {
            why = why.empty() ? "needs the player's position" : why;
            return false;
        }
        const uintptr_t mgr = f.world + o::kWorldEntityManager;
        bool ok = true;
        bool player_seen = false;
        for (const auto& [key, at] :
             {std::pair{"map_a", o::kEntityMapA}, std::pair{"map_b", o::kEntityMapB}}) {
            std::vector<std::pair<std::uint32_t, uintptr_t>> nodes;
            if (!map_values(mgr + at, 100000, &nodes)) {
                e.add(key, "unreadable");
                ok = false;
                continue;
            }
            int not_objects = 0, id_mismatch = 0, near = 0, far = 0, unplaced = 0;
            std::vector<std::pair<double, uintptr_t>> dist;
            for (const auto& [id, go] : nodes) {
                player_seen |= go == f.player;
                if (vt_rva(go) != o::kVtGameObject) {
                    ++not_objects;
                    continue;
                }
                id_mismatch += read<std::uint32_t>(go + o::kObjectId).value_or(~0u) == id ? 0 : 1;
                const uintptr_t pos = read_ptr(go + o::kObjectPositioned);
                const auto gx = read<std::int32_t>(pos + o::kPositionedGrid);
                const auto gy = read<std::int32_t>(pos + o::kPositionedGrid + 4);
                if (pos == 0 || !gx || !gy) {
                    ++unplaced;
                    continue;
                }
                const double d = std::hypot(*gx - f.grid_x, *gy - f.grid_y);
                dist.emplace_back(d, go);
                (d <= 150.0 ? near : far) += 1;
            }
            std::sort(dist.begin(), dist.end());
            std::string sample = "[";
            for (std::size_t i = 0; i < dist.size() && i < 6; ++i) {
                sample +=
                    (i ? "," : "") + std::format("{{\"d\":{},\"path\":{}}}", num(dist[i].first, 0),
                                                 json_quoted(object_path(dist[i].second)));
            }
            e.raw(key, std::format("{{\"size\":{},\"not_objects\":{},\"id_"
                                   "mismatch\":{},\"unplaced\":{},"
                                   "\"within_150\":{},\"beyond_150\":{},\"max_d\":{}"
                                   ",\"nearest\":{}}}",
                                   nodes.size(), not_objects, id_mismatch, unplaced, near, far,
                                   num(dist.empty() ? 0.0 : dist.back().first, 0), sample + "]"));
            ok &= not_objects == 0 && id_mismatch == 0;
        }
        e.add("player_in_a_map", player_seen);
        if (!ok) {
            why +=
                "a map is unreadable, or holds what is not a GameObject of its "
                "key; ";
        }
        return ok;
    });
}

// What the map (ui/map) needs: the area's name, and how the active
// entities (map A) and the others (map B) classify by their components.
void map_entities(Tally& t, const Found& f) {
    check(t, "map_entities", [&](Event& e, std::string& why) {
        if (!need(f.world, "the world", why) || !need(f.player, "the player", why)) {
            return false;
        }
        const uintptr_t area = read_ptr(f.world + o::kWorldArea);
        const auto area_id = read_wcstr(read_ptr(area), 128);
        e.add("area_id", area_id.value_or("?"));
        e.add("area_name", read_wcstr(read_ptr(area + 8), 128).value_or("?"));
        const auto player_team =
            read<std::uint16_t>(read_ptr(f.player + o::kObjectPositioned) + o::kPositionedTeam);
        e.add("player_team", std::uint32_t{player_team.value_or(0)});
        ComponentIndex index;
        constexpr const char* kKinds[] = {"Monster",  "MinimapIcon", "AreaTransition",
                                          "Waypoint", "Chest",       "NPC",
                                          "WorldItem", "Portal",     "Player"};
        bool read_both = true;
        for (const auto& [key, at] :
             {std::pair{"map_a", o::kEntityMapA}, std::pair{"map_b", o::kEntityMapB}}) {
            std::vector<std::pair<std::uint32_t, uintptr_t>> nodes;
            if (!map_values(f.world + o::kWorldEntityManager + at, 100000, &nodes)) {
                read_both = false;
                continue;
            }
            int kinds[std::size(kKinds)] = {};
            // The farthest of each kind the map marks, from the player (cells).
            double far_monster = 0.0, far_icon = 0.0, far_chest = 0.0;
            int monsters_hostile_alive = 0, monsters_other = 0;
            std::map<int, int> monster_teams;
            std::string icons = "[";
            int icon_count = 0;
            for (const auto& [id, go] : nodes) {
                for (std::size_t k = 0; k < std::size(kKinds); ++k) {
                    kinds[k] += index.find(go, kKinds[k]) != 0 ? 1 : 0;
                }
                if (f.has_position) {
                    const uintptr_t pos = read_ptr(go + o::kObjectPositioned);
                    const auto gx = read<std::int32_t>(pos + o::kPositionedGrid);
                    const auto gy = read<std::int32_t>(pos + o::kPositionedGrid + 4);
                    if (gx && gy) {
                        const double d = std::hypot(*gx - f.grid_x, *gy - f.grid_y);
                        if (index.find(go, "Monster") != 0) {
                            far_monster = (std::max)(far_monster, d);
                        }
                        if (index.find(go, "MinimapIcon") != 0) {
                            far_icon = (std::max)(far_icon, d);
                        }
                        if (index.find(go, "Chest") != 0) {
                            far_chest = (std::max)(far_chest, d);
                        }
                    }
                }
                if (index.find(go, "Monster") != 0) {
                    const auto team = read<std::uint16_t>(read_ptr(go + o::kObjectPositioned) +
                                                          o::kPositionedTeam)
                                          .value_or(0);
                    ++monster_teams[team];
                    const uintptr_t life = index.find(go, "Life");
                    const auto cur = read<std::int32_t>(life + o::kLifeLife + o::kPoolCurrent);
                    const bool hostile = (team & 0x7FFF) != (player_team.value_or(0) & 0x7FFF);
                    (hostile && cur && *cur > 0 ? monsters_hostile_alive : monsters_other) += 1;
                }
                if (const uintptr_t mi = index.find(go, "MinimapIcon"); mi != 0) {
                    if (++icon_count <= 25) {
                        icons += std::format(
                            "{}{{\"icon\":{},\"b38\":{},\"b3c\":{},\"path\":{}}}",
                            icon_count > 1 ? "," : "",
                            json_quoted(read_wcstr(read_ptr(read_ptr(mi + o::kMinimapIconRow)), 96)
                                            .value_or("?")),
                            read<std::uint8_t>(mi + o::kMinimapIconHidden).value_or(255),
                            read<std::uint8_t>(mi + 0x3C).value_or(255),
                            json_quoted(object_path(go)));
                    }
                }
            }
            std::string counts = "{";
            for (std::size_t k = 0; k < std::size(kKinds); ++k) {
                counts += std::format("{}\"{}\":{}", k ? "," : "", kKinds[k], kinds[k]);
            }
            std::string teams = "{";
            for (const auto& [team, n] : monster_teams) {
                teams += std::format("{}\"0x{:x}\":{}", teams.size() > 1 ? "," : "", team, n);
            }
            e.raw(key, std::format("{{\"size\":{},\"with\":{}}},\"monster_teams\":{}}},"
                                   "\"monsters_hostile_alive\":{},\"monsters_other\":{},"
                                   "\"farthest\":{{\"monster\":{},\"icon\":{},\"chest\":{}}},"
                                   "\"icons\":{},\"icons_listed\":{}]}}",
                                   nodes.size(), counts, teams, monsters_hostile_alive,
                                   monsters_other, num(far_monster, 0), num(far_icon, 0),
                                   num(far_chest, 0), icon_count, icons));
        }
        if (!area_id) {
            why += "the area's Id is unreadable; ";
        }
        if (!read_both) {
            why += "an entity map is unreadable; ";
        }
        return area_id && read_both;
    });
}

// The hostile, living monsters nearest the player, in both maps: their path,
// ObjectMagicProperties (vtable, rarity) and whether they have a MinimapIcon.
// Holds when each has an ObjectMagicProperties whose rarity is 0..3.
void monsters(Tally& t, const Found& f) {
    check(t, "monsters", [&](Event& e, std::string& why) {
        if (!need(f.world, "the world", why) || !need(f.player, "the player", why) ||
            !f.has_position) {
            why = why.empty() ? "needs the player's position" : why;
            return false;
        }
        const auto team_of = [](uintptr_t go) {
            return read<std::uint16_t>(read_ptr(go + o::kObjectPositioned) + o::kPositionedTeam)
                       .value_or(0) &
                   0x7FFF;
        };
        const int player_team = team_of(f.player);
        ComponentIndex index;
        struct Seen {
            double d;
            uintptr_t go;
            bool active;
        };
        std::vector<Seen> seen;
        for (const auto& [at, active] :
             {std::pair{o::kEntityMapA, true}, std::pair{o::kEntityMapB, false}}) {
            std::vector<std::pair<std::uint32_t, uintptr_t>> nodes;
            if (!map_values(f.world + o::kWorldEntityManager + at, 100000, &nodes)) {
                continue;
            }
            for (const auto& [id, go] : nodes) {
                if (index.find(go, "Monster") == 0 || team_of(go) == player_team) {
                    continue;
                }
                const auto life = read<std::int32_t>(index.find(go, "Life") + o::kLifeLife +
                                                     o::kPoolCurrent);
                const uintptr_t pos = read_ptr(go + o::kObjectPositioned);
                const auto gx = read<std::int32_t>(pos + o::kPositionedGrid);
                const auto gy = read<std::int32_t>(pos + o::kPositionedGrid + 4);
                if (!life || *life <= 0 || !gx || !gy) {
                    continue;
                }
                seen.push_back({std::hypot(*gx - f.grid_x, *gy - f.grid_y), go, active});
            }
        }
        std::ranges::sort(seen, {}, &Seen::d);
        std::map<std::uint32_t, int> rarities;
        int bad = 0;
        std::string listed = "[";
        for (std::size_t i = 0; i < seen.size(); ++i) {
            const uintptr_t omp = index.find(seen[i].go, "ObjectMagicProperties");
            const auto rarity = read<std::uint32_t>(omp + o::kObjectMagicPropertiesRarity);
            const bool good = omp != 0 && rarity && *rarity <= 3;
            bad += good ? 0 : 1;
            ++rarities[rarity.value_or(~0u)];
            if (i < 16) {
                listed += std::format(
                    "{}{{\"d\":{},\"active\":{},\"rarity\":{},\"omp_vt\":\"0x{:x}\",\"icon\":{},"
                    "\"path\":{}}}",
                    i ? "," : "", num(seen[i].d, 0), seen[i].active,
                    rarity ? std::to_string(*rarity) : std::string("null"), vt_rva(omp),
                    index.find(seen[i].go, "MinimapIcon") != 0, json_quoted(object_path(seen[i].go)));
            }
        }
        std::string counts = "{";
        for (const auto& [r, n] : rarities) {
            counts += std::format("{}\"{}\":{}", counts.size() > 1 ? "," : "", static_cast<int>(r), n);
        }
        e.add("hostile_alive", static_cast<std::uint64_t>(seen.size()));
        e.raw("by_rarity", counts + "}");
        e.raw("nearest", listed + "]");
        if (bad != 0) {
            why += std::format("{} without an ObjectMagicProperties rarity of 0..3; ", bad);
        }
        return bad == 0;
    });
}

// Stat containers as JSON, each once by address: its class, its parent's
// address and its own stats by name (data.md "Stats"). Names come from the
// first StatContainer's Stats.dat; `why` collects what did not read.
class StatDump {
   public:
    // The container at `c` and its parents; their address ("0x..").
    std::string add(uintptr_t c, std::string& why) {
        const std::string key = std::format("\"0x{:x}\"", c);
        // Names first: from the chain's StatContainer.
        for (uintptr_t r = c; r != 0 && rows_ == 0;) {
            const std::uint32_t vt = vt_rva(r);
            if (vt == o::kVtStatContainer) {
                names_from(r, why);
                break;
            }
            r = vt == o::kVtStatOverlay ? read_ptr(r + o::kStatOverlayParent) : 0;
        }
        for (int depth = 0; c != 0 && depth < 8 && !done_.contains(c); ++depth) {
            done_.insert(c);
            const std::uint32_t vt = vt_rva(c);
            std::uint32_t at = 0, size = 0, value = 0, parent = 0;
            if (vt == o::kVtStatOverlay) {
                at = o::kStatOverlayPairs, size = 8, value = 4, parent = o::kStatOverlayParent;
            } else if (vt == o::kVtStatContainer) {
                at = o::kStatEntries, size = o::kStatEntrySize, value = o::kStatEntryValue;
                parent = o::kStatParent;
            } else {
                why += std::format("a stat container of class 0x{:x}; ", vt);
                break;
            }
            const uintptr_t b = read_ptr(c + at);
            const uintptr_t en = read_ptr(c + at + 8);
            const std::uint64_t n = b != 0 && en >= b ? (en - b) / size : 0;
            std::string stats = "{";
            for (std::uint64_t i = 0; i < n && i < 4096; ++i) {
                const auto id = read<std::int32_t>(b + i * size).value_or(0);
                const auto v = read<std::int32_t>(b + i * size + value).value_or(0);
                stats += std::format("{}{}:{}", i ? "," : "", json_quoted(name(id)), v);
                ids_.emplace(name(id), id);
            }
            const uintptr_t up = read_ptr(c + parent);
            out_ += std::format("{}\"0x{:x}\":{{\"vt\":\"0x{:x}\",\"parent\":\"0x{:x}\",\"stats\":{}}}}}",
                                out_.empty() ? "" : ",", c, vt, up, stats);
            c = up;
        }
        return key;
    }
    [[nodiscard]] std::string json() const { return "{" + out_ + "}"; }
    // The ids of the stats written, by name.
    [[nodiscard]] std::string ids() const {
        std::string out = "{";
        for (const auto& [n, id] : ids_) {
            out += std::format("{}{}:{}", out.size() > 1 ? "," : "", json_quoted(n), id);
        }
        return out + "}";
    }

   private:
    void names_from(uintptr_t container, std::string& why) {
        if (rows_ != 0) {
            return;
        }
        const uintptr_t table = read_ptr(read_ptr(container + o::kStatStatsDat) + o::kResourceData);
        const uintptr_t b = read_ptr(table);
        const uintptr_t e = read_ptr(table + 8);
        if (b == 0 || e <= b || (e - b) % o::kStatsRowSize != 0 ||
            read_wcstr(read_ptr(b)).value_or("") != "level") {
            why += "Stats.dat's rows (row 0 is not \"level\"); ";
            return;
        }
        rows_ = b;
        count_ = (e - b) / o::kStatsRowSize;
    }
    [[nodiscard]] std::string name(std::int32_t id) const {
        if (rows_ == 0 || id < 1 || static_cast<std::uint64_t>(id) > count_) {
            return std::format("#{}", id);
        }
        return read_wcstr(read_ptr(rows_ + (id - 1) * o::kStatsRowSize), 128)
            .value_or(std::format("#{}", id));
    }

    std::set<uintptr_t> done_;
    std::map<std::string, std::int32_t> ids_;
    std::string out_;
    uintptr_t rows_ = 0;
    std::uint64_t count_ = 0;
};

// What the damage estimate reads (monsters.md "Damage"): the nearest hostile
// monster's own stats and each of its skills' (set 0 and the additional
// sets), and the player's, all with their parents.
void damage_stats(Tally& t, const Found& f) {
    check(t, "damage_stats", [&](Event& e, std::string& why) {
        if (!need(f.world, "the world", why) || !need(f.player, "the player", why) ||
            !f.has_position) {
            why = why.empty() ? "needs the player's position" : why;
            return false;
        }
        const auto team_of = [](uintptr_t go) {
            return read<std::uint16_t>(read_ptr(go + o::kObjectPositioned) + o::kPositionedTeam)
                       .value_or(0) &
                   0x7FFF;
        };
        ComponentIndex index;
        std::vector<std::pair<std::uint32_t, uintptr_t>> nodes;
        map_values(f.world + o::kWorldEntityManager + o::kEntityMapA, 100000, &nodes);
        // The nearest of each monster type (its path without the level), up to 8.
        std::map<std::string, std::pair<double, uintptr_t>> nearest;
        for (const auto& [id, go] : nodes) {
            if (index.find(go, "Monster") == 0 || team_of(go) == team_of(f.player) ||
                index.find(go, "Actor") == 0) {
                continue;
            }
            const auto life =
                read<std::int32_t>(index.find(go, "Life") + o::kLifeLife + o::kPoolCurrent);
            const uintptr_t pos = read_ptr(go + o::kObjectPositioned);
            const auto gx = read<std::int32_t>(pos + o::kPositionedGrid);
            const auto gy = read<std::int32_t>(pos + o::kPositionedGrid + 4);
            if (!life || *life <= 0 || !gx || !gy) {
                continue;
            }
            const double d = std::hypot(*gx - f.grid_x, *gy - f.grid_y);
            std::string path = object_path(go);
            path.resize(std::min(path.size(), path.rfind('@')));
            if (auto [it, fresh] = nearest.try_emplace(path, d, go); !fresh && d < it->second.first) {
                it->second = {d, go};
            }
        }
        std::vector<std::tuple<double, std::string, uintptr_t>> picked;
        for (const auto& [path, at] : nearest) {
            picked.emplace_back(at.first, path, at.second);
        }
        std::ranges::sort(picked);
        picked.resize(std::min<std::size_t>(picked.size(), 8));
        const auto stats = f.components.find("Stats");
        if (stats == f.components.end() || !need(stats->second, "the player's Stats", why)) {
            return false;
        }
        StatDump dump;
        e.raw("player", dump.add(read_ptr(stats->second + o::kStatsContainer), why));
        if (picked.empty()) {
            why += "no hostile monster alive in the active entity map; ";
            e.raw("containers", dump.json());
            e.raw("ids", dump.ids());
            return false;
        }
        std::string monsters = "[";
        for (const auto& [d, path, monster] : picked) {
            std::string skills = "[";
            const uintptr_t manager = index.find(monster, "Actor") + o::kActorSkillManager;
            const uintptr_t b = read_ptr(manager + o::kSkillManagerSkills);
            const uintptr_t en = read_ptr(manager + o::kSkillManagerSkills + 8);
            bool first = true;
            for (uintptr_t p = b; b != 0 && p < en && (p - b) / 16 < 64; p += 16) {
                const uintptr_t skill = read_ptr(p);
                const uintptr_t granted = read_ptr(read_ptr(skill + o::kAsiGrantedEffectPerLevel));
                if (granted == 0) {
                    continue;  // a built-in
                }
                std::string sets = "[";
                const uintptr_t sb = read_ptr(skill + o::kAsiStatSets);
                const uintptr_t se = read_ptr(skill + o::kAsiStatSets + 8);
                for (uintptr_t q = sb; sb != 0 && q < se && (q - sb) / 16 < 16; q += 16) {
                    sets += (q != sb ? "," : "") + dump.add(read_ptr(q), why);
                }
                skills += std::format(
                    "{}{{\"granted_effect\":{},\"stats\":{},\"sets\":{}]}}", first ? "" : ",",
                    json_quoted(read_wcstr(read_ptr(granted), 128).value_or("?")),
                    dump.add(read_ptr(skill + o::kAsiStats), why), sets);
                first = false;
            }
            monsters += std::format(
                "{}{{\"path\":{},\"distance\":{},\"stats\":{},\"skills\":{}]}}",
                monsters.size() > 1 ? "," : "", json_quoted(path), num(d, 0),
                dump.add(read_ptr(index.find(monster, "Stats") + o::kStatsContainer), why), skills);
        }
        e.raw("monsters", monsters + "]");
        e.raw("containers", dump.json());
        e.raw("ids", dump.ids());
        return why.empty();
    });
}

// `n` bytes at `at` as hex ("" when unreadable).
std::string hex_bytes(uintptr_t at, std::size_t n) {
    std::vector<std::uint8_t> b(n);
    if (at == 0 || !read_bytes(at, b.data(), n)) {
        return "";
    }
    std::string s;
    for (const std::uint8_t v : b) {
        s += std::format("{:02x}", v);
    }
    return s;
}

// What is near the player, and what is not a monster but can be targeted or
// is a chest at any distance, nearest first: each entity's path and components,
// and the fields that tell what can be interacted with (entities.md "Chest",
// "Targetable"): its rarity, a Chest's opened and locked and its descriptor's flags,
// Targetable's flags (+0x68..+0x77), InteractionAction's (+0x50..+0x53).
void nearby(Tally& t, const Found& f) {
    check(t, "nearby", [&](Event& e, std::string& why) {
        if (!need(f.world, "the world", why) || !f.has_position) {
            why = why.empty() ? "needs the player's position" : why;
            return false;
        }
        constexpr double kWithin = 40.0;
        ComponentIndex index;
        std::vector<std::tuple<double, bool, std::uint32_t, uintptr_t>> near;
        for (const auto& [at, active] :
             {std::pair{o::kEntityMapA, true}, std::pair{o::kEntityMapB, false}}) {
            std::vector<std::pair<std::uint32_t, uintptr_t>> nodes;
            if (!map_values(f.world + o::kWorldEntityManager + at, 100000, &nodes)) {
                why = "an entity map is unreadable";
                return false;
            }
            for (const auto& [id, go] : nodes) {
                const uintptr_t pos = read_ptr(go + o::kObjectPositioned);
                const auto gx = read<std::int32_t>(pos + o::kPositionedGrid);
                const auto gy = read<std::int32_t>(pos + o::kPositionedGrid + 4);
                if (go == f.player || !gx || !gy) {
                    continue;
                }
                const double d = std::hypot(*gx - f.grid_x, *gy - f.grid_y);
                const bool interactable = index.find(go, "Monster") == 0 &&
                                          (index.find(go, "Targetable") != 0 ||
                                           index.find(go, "Chest") != 0);
                if (d <= kWithin || interactable) {
                    near.emplace_back(d, active, id, go);
                }
            }
        }
        std::ranges::sort(near);
        std::string list = "[";
        for (std::size_t i = 0; i < near.size() && i < 120; ++i) {
            const auto& [d, active, id, go] = near[i];
            std::string names = "[";
            for (const auto& [n, k] : index.names(go)) {
                names += std::format("{}{}", names.size() > 1 ? "," : "", json_quoted(n));
            }
            std::string extra;
            if (const uintptr_t c = index.find(go, "Chest"); c != 0) {
                const uintptr_t desc = read_ptr(c + o::kChestDescriptor);
                extra += std::format(
                    ",\"chest\":{{\"opened\":{},\"locked\":{},\"c160\":\"{}\",\"desc20\":\"{}\","
                    "\"desc48\":\"0x{:x}\"}}",
                    read<std::uint8_t>(c + o::kChestOpened).value_or(255),
                    read<std::uint8_t>(c + o::kChestLocked).value_or(255), hex_bytes(c + 0x168, 0x18),
                    hex_bytes(desc + 0x20, 0x10), read_ptr(desc + 0x48));
            }
            if (const uintptr_t c = index.find(go, "ObjectMagicProperties"); c != 0) {
                const auto rarity = read<std::uint32_t>(c + o::kObjectMagicPropertiesRarity);
                extra += std::format(",\"rarity\":{}",
                                     rarity ? std::to_string(*rarity) : std::string("null"));
            }
            if (const uintptr_t c = index.find(go, "Targetable"); c != 0) {
                extra += std::format(",\"targetable\":\"{}\"", hex_bytes(c + 0x68, 0x10));
            }
            if (const uintptr_t c = index.find(go, "InteractionAction"); c != 0) {
                extra += std::format(",\"interaction\":\"{}\"", hex_bytes(c + 0x50, 4));
            }
            if (const uintptr_t c = index.find(go, "MinimapIcon"); c != 0) {
                extra += std::format(
                    ",\"icon\":{}",
                    json_quoted(read_wcstr(read_ptr(read_ptr(c + o::kMinimapIconRow)), 96).value_or("?")));
            }
            list += std::format("{}{{\"d\":{},\"active\":{},\"id\":{},\"path\":{},\"components\":{}]{}}}",
                                i ? "," : "", num(d, 0), active, id, json_quoted(object_path(go)),
                                names, extra);
        }
        e.add("count", static_cast<std::uint64_t>(near.size()));
        e.raw("entities", list + "]");
        return true;
    });
}

// {"vt", "visible", "name", "children"} of a control.
std::string control_json(uintptr_t c) {
    const auto flags = read<std::uint32_t>(c + o::kUiFlags).value_or(0);
    const auto f = [&](std::uint32_t at) { return num(read<float>(c + at).value_or(NAN), 1); };
    return std::format("\"vt\":\"0x{:x}\",\"visible\":{},\"name\":{},\"children\":{},"
                       "\"flags\":\"0x{:x}\",\"pos\":[{},{}],\"size\":[{},{}],\"mode\":{},"
                       "\"scale\":{}",
                       vt_rva(c), (flags & o::kUiFlagVisible) != 0,
                       json_quoted(read_wstring(c + o::kUiName, 128).value_or("?")),
                       ptr_vector(c + o::kUiChildren, 4096).size(), flags, f(o::kUiPosition),
                       f(o::kUiPosition + 4), f(o::kUiSize), f(o::kUiSize + 4),
                       read<std::uint8_t>(c + o::kUiScaleMode).value_or(0xFF),
                       num(read<float>(c + o::kUiScale).value_or(NAN), 3));
}

void ui(Tally& t, const Found& f) {
    check(t, "ui", [&](Event& e, std::string& why) {
        if (!need(f.ui_root, "the UI root", why)) {
            return false;
        }
        e.hex("root_flags", read<std::uint32_t>(f.ui_root + o::kUiFlags).value_or(0));
        e.raw("root", "{" + control_json(f.ui_root) + "}");
        // The open side panels (ui.md: what HidePanel closes).
        std::string open = "[";
        for (std::uint32_t k = 0; k < 2; ++k) {
            const uintptr_t c = read_ptr(f.ui_root + o::kUiRootOpenPanels + k * 8);
            open += (k ? "," : "") + (c == 0 ? std::string("null") : "{" + control_json(c) + "}");
        }
        e.raw("open_panels", open + "]");
        e.add("inventory_open", control_visible(read_ptr(f.ui_root + o::kUiRootInventory)));
        e.add("stash_open", control_visible(read_ptr(f.ui_root + o::kUiRootStash)));
        e.add("passive_tree_open", control_visible(read_ptr(f.ui_root + o::kUiRootPassiveTree)));
        e.add("character_open", control_visible(read_ptr(f.ui_root + o::kUiRootCharacter)));
        e.add("world_map_open", control_visible(read_ptr(f.ui_root + o::kUiRootWorldMap)));
        // The Esc menu (guess: the PauseScreen's visible flag), and what else
        // might say so: the EscapeState's own flags.
        const uintptr_t pause = pause_screen(f.the_game);
        e.add("pause_menu_open", control_visible(pause));
        e.raw("pause_screen", pause != 0 ? "{" + control_json(pause) + std::format(
                                  ",\"flags\":\"0x{:x}\"}}",
                                  read<std::uint32_t>(pause + o::kUiFlags).value_or(0))
                                         : std::string("null"));
        const uintptr_t escape = read_ptr(f.the_game + o::kTheGameSlots +
                                          o::kTheGameSlotEscape * o::kSharedPtrSize);
        std::uint8_t state_flags[5] = {};
        read_bytes(escape + 0x208, state_flags, sizeof(state_flags));
        // The UI above the in-game root: its ancestors, and the topmost
        // root's visible children (a menu that is not under the in-game root).
        std::string up = "[";
        uintptr_t top = f.ui_root;
        for (int depth = 0; depth < 16; ++depth) {
            const uintptr_t parent = read_ptr(top + o::kUiParent);
            if (parent == 0 || parent == top) {
                break;
            }
            top = parent;
            up += (up.size() > 1 ? "," : "") + std::string("{") + control_json(top) + "}";
        }
        e.raw("ancestors", up + "]");
        std::string top_children = "[";
        const auto tops = ptr_vector(top + o::kUiChildren, 1024);
        for (std::size_t i = 0; i < tops.size(); ++i) {
            if (control_visible(tops[i])) {
                top_children += (top_children.size() > 1 ? "," : "") +
                                std::format("{{\"i\":{},{}}}", i, control_json(tops[i]));
            }
        }
        e.raw("top_visible_children", top_children + "]");
        e.add("top_children", std::uint64_t{tops.size()});
        // TheGame's stack, its copy and its deferred queue, raw.
        std::uintptr_t tg[10] = {};
        read_bytes(f.the_game + 0x10, tg, sizeof(tg));
        e.raw("the_game_raw", std::format("{{\"stack\":[\"0x{:x}\",\"0x{:x}\"],\"copy\":[\"0x{:x}\",\"0x{:x}\"],"
                                          "\"iterating\":{},\"pending\":{}}}",
                                          tg[0], tg[1], tg[3], tg[4], tg[6],
                                          read<std::uint64_t>(f.the_game + 0x140).value_or(0)));
        e.raw("escape_state", std::format("{{\"vt\":\"0x{:x}\",\"bytes_208\":[{},{},{},{},{}]}}",
                                          vt_rva(escape), state_flags[0], state_flags[1],
                                          state_flags[2], state_flags[3], state_flags[4]));
        // The panels the root holds: the visible ones, by offset.
        std::string panels = "[";
        int held = 0;
        for (std::uint32_t at = o::kUiRootPanelsBegin; at <= o::kUiRootPanelsEnd; at += 8) {
            const uintptr_t c = read_ptr(f.ui_root + at);
            held += rva(read_ptr(c)) != 0 ? 1 : 0;
            if (control_visible(c)) {
                panels += (panels.size() > 1 ? "," : "") +
                          std::format("{{\"at\":\"0x{:x}\",{}}}", at, control_json(c));
            }
        }
        e.add("held_panels", held);
        e.raw("visible_panels", panels + "]");
        // The root's children: every visible one; the hidden ones counted.
        const auto children = ptr_vector(f.ui_root + o::kUiChildren, 1024);
        e.add("children", std::uint64_t{children.size()});
        std::string out = "[";
        int wrong_parent = 0, hidden = 0;
        for (std::size_t i = 0; i < children.size(); ++i) {
            const uintptr_t c = children[i];
            wrong_parent += read_ptr(c + o::kUiParent) == f.ui_root ? 0 : 1;
            if (!control_visible(c)) {
                ++hidden;
                continue;
            }
            out += (out.size() > 1 ? "," : "") + std::format("{{\"i\":{},{}}}", i, control_json(c));
        }
        e.raw("visible_children", out + "]");
        e.add("hidden_children", hidden);
        e.add("parent_mismatches", wrong_parent);
        if (wrong_parent != 0) {
            why = "children whose parent is not the root";
        }
        return wrong_parent == 0 && !children.empty();
    });
}

void inventories(Tally& t, const Found& f) {
    check(t, "inventories", [&](Event& e, std::string& why) {
        if (!need(f.instance_session, "the instance session", why)) {
            return false;
        }
        const uintptr_t set = f.instance_session + o::kInstanceSessionInventories;
        const uintptr_t b = read_ptr(set + o::kInventorySetEntries);
        const uintptr_t en = read_ptr(set + o::kInventorySetEntries + 8);
        if (b == 0 || en < b || (en - b) % o::kInventorySetEntrySize != 0 ||
            (en - b) / o::kInventorySetEntrySize > 512) {
            why = "the entries are not a vector of 24-byte entries";
            return false;
        }
        const std::uint64_t n = (en - b) / o::kInventorySetEntrySize;
        e.add("count", n);
        std::string out = "[";
        bool sorted = true;
        std::uint32_t last = 0;
        for (std::uint64_t i = 0; i < n && i < 64; ++i) {
            const uintptr_t p = b + i * o::kInventorySetEntrySize;
            const std::uint32_t id = read<std::uint32_t>(p).value_or(0);
            sorted &= i == 0 || id > last;
            last = id;
            const uintptr_t inv = read_ptr(p + 8);
            out +=
                (i ? "," : "") + std::format(
                                     "{{\"id\":{},\"type\":{},\"cols\":{},\"rows\":{},"
                                     "\"items\":{}}}",
                                     id, read<std::int32_t>(inv + o::kInventoryType).value_or(-1),
                                     read<std::int32_t>(inv + o::kInventoryCols).value_or(-1),
                                     read<std::int32_t>(inv + o::kInventoryRows).value_or(-1),
                                     read<std::uint64_t>(inv + o::kInventoryItemCount).value_or(0));
        }
        e.raw("inventories", out + "]");
        if (!sorted) {
            why = "the ids are not sorted";
        }
        return sorted && n != 0;
    });
}

}  // namespace

int capture() {
    const auto from = std::chrono::steady_clock::now();
    const Image& img = image();
    {
        auto e = events().event("capture");
        e.add("what", "begin").hex("image_timestamp", img.timestamp).hex("offsets_of", o::kBuild);
        events().write(std::move(e));
    }
    if (img.timestamp != o::kBuild) {
        auto e = events().event("capture");
        e.add("what", "end")
            .add("ok", false)
            .add("why", "the game is not the build the offsets are of");
        events().write(std::move(e));
        return -1;
    }
    Tally t;
    Found f;
    uintptr_t holder = 0;
    globals(t, &f.the_game, &holder);
    the_game(t, f);
    in_game_state(t, f);
    sessions(t, f, holder);
    local_player(t, f);
    components(t, f);
    life(t, f);
    positioned(t, f);
    player_and_actor(t, f);
    buffs(t, f);
    stats(t, f);
    camera(t, f);
    tile_map(t, f);
    explored(t, f);
    entities(t, f);
    map_entities(t, f);
    monsters(t, f);
    damage_stats(t, f);
    nearby(t, f);
    ui(t, f);
    inventories(t, f);
    auto e = events().event("capture");
    e.add("what", "end").add("ok", t.failed == 0).add("checks", t.checks).add("failed", t.failed);
    e.add(
        "ms",
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    events().write(std::move(e));
    return t.failed;
}

}  // namespace poe2::game
