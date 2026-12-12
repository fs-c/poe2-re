#include "game/scene.hpp"

#include "base/event_log.hpp"
#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"

#include <algorithm>
#include <chrono>
#include <format>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

// How often the walk grid (doors open, the area grows) and the marks are read
// again while a map wants them.
constexpr double kWalkEvery = 2.0;
constexpr double kMarksEvery = 0.25;

double now_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

}  // namespace

bool CameraView::project(float x, float y, float z, float dw, float dh, float* sx, float* sy) const {
    const float v[4] = {x, y, z, 1.0f};
    float c[4] = {};
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i) {
            c[j] += v[i] * world_to_clip[static_cast<std::size_t>(i * 4 + j)];
        }
    }
    if (c[3] <= 1e-6f || width <= 0.0f || height <= 0.0f) {
        return false;
    }
    // The camera's viewport in pixels, scaled to the display.
    *sx = (c[0] / c[3] + 1.0f) * 0.5f * width * (dw / width);
    *sy = (1.0f - c[1] / c[3]) * 0.5f * height * (dh / height);
    return true;
}

const Scene& Reader::update(bool want_map) {
    read_scene(want_map);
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

const Scene& Reader::read_scene(bool want_map) {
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
        s.world = r.world;
        index_.clear();
        strongboxes_.clear();
        logged_no_rarity_ = false;
        s.walk.reset();
        s.marks.clear();
        walk_at_ = marks_at_ = -1e9;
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
    s.player_z = read<float>(index_.find(r.player, "Render") + o::kRenderZ).value_or(0.0f);

    const uintptr_t cam = r.camera_controller + o::kControllerCamera;
    const auto cw = read<std::int32_t>(cam + o::kCameraWidth);
    const auto ch = read<std::int32_t>(cam + o::kCameraHeight);
    if (r.camera_controller == 0 || !cw || !ch ||
        !read_bytes(cam + o::kCameraWorldToClip, s.camera.world_to_clip.data(),
                    sizeof(s.camera.world_to_clip))) {
        s.why = "the camera is unreadable";
        return s;
    }
    s.camera.width = static_cast<float>(*cw);
    s.camera.height = static_cast<float>(*ch);

    if (!read_cover(r)) {
        s.why = "the UI root's geometry is not as expected";
        return s;
    }

    log_action(r.player);
    if (want_map) {
        const double t = now_s();
        if (t - walk_at_ >= kWalkEvery) {
            walk_at_ = t;
            read_walk(r.world);
        }
        if (t - marks_at_ >= kMarksEvery) {
            marks_at_ = t;
            read_marks(r.world, r.player);
        }
    }
    s.ok = true;
    s.why.clear();
    return s;
}

void Reader::read_walk(uintptr_t world) {
    const uintptr_t tm = world + o::kWorldTileMap;
    const auto cols = read<std::int32_t>(tm + o::kTileMapCols);
    const auto rows = read<std::int32_t>(tm + o::kTileMapRows);
    const auto bpr = read<std::int32_t>(tm + o::kTileMapBytesPerRow);
    const uintptr_t begin = read_ptr(tm + o::kTileMapLayers);
    const uintptr_t end = read_ptr(tm + o::kTileMapLayers + 8);
    if (!cols || !rows || !bpr || *cols <= 0 || *rows <= 0 || *bpr <= 0 || *cols > 1000 ||
        *rows > 1000) {
        return;
    }
    const int height = *rows * o::kCellsPerTile;
    const std::size_t size = static_cast<std::size_t>(*bpr) * static_cast<std::size_t>(height);
    if (begin == 0 || end < begin || end - begin != size) {
        return;
    }
    auto walk = std::make_shared<WalkGrid>();
    walk->width = *cols * o::kCellsPerTile;
    walk->height = height;
    walk->bytes_per_row = *bpr;
    walk->packed.resize(size);
    if (!read_bytes(begin, walk->packed.data(), size)) {
        return;
    }
    if (!scene_.walk || scene_.walk->packed != walk->packed ||
        scene_.walk->width != walk->width) {
        scene_.walk = std::move(walk);
    }
}

void Reader::read_marks(uintptr_t world, uintptr_t player) {
    std::vector<Mark> marks;
    const auto team_of = [](uintptr_t entity) {
        return read<std::uint16_t>(read_ptr(entity + o::kObjectPositioned) + o::kPositionedTeam)
                   .value_or(0) &
               0x7FFF;
    };
    const int player_team = team_of(player);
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
            strongboxes_.see(index_, id, entity, active);
            Mark m;
            m.active = active;
            if (const uintptr_t icon = index_.find(entity, "MinimapIcon"); icon != 0) {
                m.kind = index_.find(entity, "AreaTransition") != 0 ? MarkKind::Exit : MarkKind::Poi;
                m.icon = read_wcstr(read_ptr(read_ptr(icon + o::kMinimapIconRow)), 96).value_or("");
            } else if (index_.find(entity, "Monster") != 0) {
                const auto life =
                    read<std::int32_t>(index_.find(entity, "Life") + o::kLifeLife + o::kPoolCurrent);
                if (team_of(entity) == player_team || !life || *life <= 0) {
                    continue;
                }
                const auto rarity =
                    read<std::uint32_t>(index_.find(entity, "ObjectMagicProperties") +
                                        o::kObjectMagicPropertiesRarity);
                if (!rarity || *rarity > static_cast<std::uint32_t>(Rarity::Unique)) {
                    // Every hostile monster has one (the capture's "monsters"
                    // check): one without is left off the map, and told.
                    if (!logged_no_rarity_) {
                        logged_no_rarity_ = true;
                        auto e = events().event("marks");
                        e.add("ok", false).add("why", "a monster without a rarity of 0..3");
                        e.add("path", object_path(entity));
                        e.add("rarity", static_cast<std::int64_t>(rarity.value_or(~0u)));
                        events().write(std::move(e));
                    }
                    continue;
                }
                m.kind = MarkKind::Monster;
                m.rarity = static_cast<Rarity>(*rarity);
            } else if (index_.find(entity, "Player") != 0) {
                m.kind = MarkKind::OtherPlayer;
            } else {
                continue;
            }
            const uintptr_t pos = read_ptr(entity + o::kObjectPositioned);
            const auto x = read<float>(pos + o::kPositionedWorld);
            const auto y = read<float>(pos + o::kPositionedWorld + 4);
            if (!x || !y) {
                continue;
            }
            m.x = *x / o::kWorldPerGrid;
            m.y = *y / o::kWorldPerGrid;
            marks.push_back(std::move(m));
        }
    }
    strongboxes_.done();
    scene_.marks = std::move(marks);
}

bool Reader::read_cover(const Roots& r) {
    // The root is the base resolution (mode 3, UI units of the whole view).
    const auto root_w = read<float>(r.ui_root + o::kUiSize);
    const auto root_h = read<float>(r.ui_root + o::kUiSize + 4);
    if (!root_w || !root_h || *root_w <= 0.0f || *root_h <= 0.0f ||
        read<std::uint8_t>(r.ui_root + o::kUiScaleMode).value_or(0) != 3 ||
        read<float>(r.ui_root + o::kUiScale).value_or(0.0f) != 1.0f ||
        read<float>(r.ui_root + o::kUiPosition).value_or(1.0f) != 0.0f) {
        return false;
    }
    const float aspect = scene_.camera.width / scene_.camera.height;

    // The windows on the root (ui.md "What covers the view"): which part of
    // the view's width each takes, as a fraction.
    struct Window {
        uintptr_t control;
        float x0, x1;
        char side;  // 'l', 'c', 'r': where its middle is
    };
    std::vector<Window> windows;
    const uintptr_t world_overlay = read_ptr(r.ui_root + o::kUiRootWorldOverlay);
    if (world_overlay == 0) {
        return false;
    }
    for (const uintptr_t c : ptr_vector(r.ui_root + o::kUiChildren, 1024)) {
        const std::uint32_t flags = read<std::uint32_t>(c + o::kUiFlags).value_or(0);
        if (c == world_overlay || (flags & o::kUiFlagVisible) == 0 ||
            (flags & o::kUiFlagPanel) == 0) {
            continue;
        }
        const float x = read<float>(c + o::kUiPosition).value_or(0.0f);
        const float w = read<float>(c + o::kUiSize).value_or(0.0f);
        const float scale = read<float>(c + o::kUiScale).value_or(1.0f);
        if (w <= 0.0f) {
            continue;
        }
        // The view's width in the control's units: mode 2 scales both axes by
        // the height (get_scale_for_mode), 1 and 3 the width by the width.
        const std::uint8_t mode = read<std::uint8_t>(c + o::kUiScaleMode).value_or(0);
        const float view_w = mode == 2 ? *root_h * aspect
                             : mode == 1 || mode == 3 ? *root_w
                                                      : scene_.camera.width;
        Window win{c, x * scale / view_w, (x + w) * scale / view_w, 'c'};
        const float mid = (win.x0 + win.x1) / 2;
        win.side = mid < 0.4f ? 'l' : mid > 0.6f ? 'r' : 'c';
        windows.push_back(win);
    }

    const uintptr_t stack_end = read_ptr(r.the_game + o::kTheGameStackEnd);
    const uintptr_t top = stack_end != 0 ? read_ptr(stack_end - o::kSharedPtrSize) : 0;
    const auto on = [&](char side) {
        return std::ranges::any_of(windows, [&](const Window& w) { return w.side == side; });
    };
    std::string& cover = scene_.cover;
    cover = top != r.in_game                                         ? "another state"
            : control_visible(pause_screen(r.the_game))              ? "the Esc menu"
            : control_visible(read_ptr(r.ui_root + o::kUiRootFloatingPauseScreen))
                ? "the Esc menu (floating)"
            : on('c')               ? "a window in the middle"
            : on('l') && on('r')    ? "windows on both sides"
                                    : "";

    // Logged as it changes, with the windows it saw.
    std::string seen = "[";
    for (const Window& w : windows) {
        seen += std::format("{}{{\"vt\":\"0x{:x}\",\"name\":", seen.size() > 1 ? "," : "",
                            vt_rva(w.control));
        json_string(seen, read_wstring(w.control + o::kUiName, 64).value_or("?"));
        seen += std::format(",\"side\":\"{}\",\"x\":[{:.2f},{:.2f}]}}", w.side, w.x0, w.x1);
    }
    seen += "]";
    if (cover + seen != logged_cover_) {
        logged_cover_ = cover + seen;
        auto e = events().event("cover");
        e.add("by", cover).raw("windows", seen);
        events().write(std::move(e));
    }
    return true;
}

void Reader::log_action(uintptr_t player) {
    const uintptr_t actor = index_.find(player, "Actor");
    const uintptr_t action = read_ptr(actor + o::kActorCurrentAction);
    const std::uint16_t skill =
        action != 0 ? read<std::uint16_t>(action + o::kActionSkillId).value_or(0) : 0;
    if (action == last_action_ && skill == last_skill_) {
        return;
    }
    last_action_ = action;
    last_skill_ = skill;
    auto e = events().event("action");
    e.add("idle", action == 0);
    if (action != 0) {
        e.hex("skill_id", skill).hex("vt", vt_rva(action));
        e.hex("state_flags", read<std::uint32_t>(actor + o::kActorStateFlags).value_or(0));
    }
    events().write(std::move(e));
}

}  // namespace poe2::game
