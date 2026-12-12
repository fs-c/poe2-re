#include "game/game_map.hpp"

#include "base/event_log.hpp"
#include "game/access.hpp"
#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"
#include "game/pattern.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

// The floor: a reveal centred kFloorDistance radii west of the map, so that
// 2 * (1 - d / r) is kFloor across it (to 2 * cols / kFloorRadius).
constexpr float kFloor = 0.15f;
constexpr float kFloorRadius = 1.0e6f;
constexpr float kFloorDistance = 1.0f - kFloor / 2.0f;

// Zoom: a factor per wheel notch, within these, of the game's zoom.
constexpr float kZoomStep = 1.15f;
constexpr float kZoomMin = 0.15f;
constexpr float kZoomMax = 4.0f;
// A map drawn this recently is the one the wheel zooms.
constexpr std::uint64_t kDrawnWithinMs = 250;

// Where a monster was last seen: at most this opacity, fading out over
// kLastSeenFor.
constexpr float kLastSeenOpacity = 0.6f;
// The marks' sizes are in pixels at this viewport height.
constexpr float kBaseHeight = 1440.0f;
// A game icon of the same row this near (world units) is the entity's own.
constexpr float kSameIconWithin = 150.0f;
constexpr std::uint32_t kMaxIconRows = 5000;

using RenderRevealFn = void (*)(uintptr_t minimap, uintptr_t context, const float* reveal,
                                float radius);
using AbsolutePositionFn = float* (*)(uintptr_t control, float* out);
using UiRectToScreenFn = float* (*)(uintptr_t control, float* out, const float* rect);
using DatGetFn = uintptr_t* (*)(uintptr_t* out);
using HeightAtWorldFn = float (*)(uintptr_t tile_map, const float* world);

#pragma pack(push, 1)
// An entry of MapView+0x308 (offsets.hpp).
struct MapIcon {
    std::uint32_t row = 0;
    float world[3] = {};  // z the height, positive up
    float pixels = 0.0f;
    std::uint8_t clip = 0;
    std::uint8_t see_all = 0;
    std::uint8_t pad[2] = {};
    std::int32_t mode = 0;
};
#pragma pack(pop)
static_assert(sizeof(MapIcon) == o::kMapIconSize);
static_assert(offsetof(MapIcon, see_all) == o::kMapIconSeeAll);
using IconsGrowFn = void (*)(uintptr_t vector, uintptr_t where, const MapIcon* entry);

// What the map shows of the scene, from the Present thread to the UIRender
// task.
struct Shape {
    enum class Kind : std::uint8_t { Interactable, Chest, Strongbox, Monster };  // drawn in this order
    Kind kind = Kind::Monster;
    Rarity rarity = Rarity::Normal;
    Encounter encounter = Encounter::Running;  // a strongbox's: running or done
    bool asleep = false;  // a monster in the inactive entity map
    float x = 0.0f;       // world
    float y = 0.0f;
    float opacity = 1.0f;  // less where a monster was last seen
    float reach = 0.0f;    // a monster's, world units
};
struct Icon {
    std::string id;  // MinimapIcons
    float x = 0.0f;  // world
    float y = 0.0f;
};
struct Marks {
    std::vector<Shape> shapes;
    std::vector<Icon> icons;
    std::vector<GroundEffect> grounds;
    std::vector<Attack> attacks;
};
std::mutex g_marks_mutex;
std::shared_ptr<const Marks> g_marks;

// Per map (the large, the corner): our factor (the window thread sets it)
// and when it last drew (GetTickCount64).
struct ZoomInput {
    std::atomic<float> factor{1.0f};
    std::atomic<std::uint64_t> drawn_ms{0};
};
std::array<ZoomInput, 2> g_zoom;

// What MapView::draw leaves for its labels' projection (offsets.hpp).
struct Projection {
    float centre[3] = {};
    float origin[2] = {};
    float zoom = 0.0f;
    std::array<float, 16> m{};
    float vw = 0.0f;
    float vh = 0.0f;
    float control[2] = {};  // the control's top-left, pixels

    bool read_from(const MapSites& s, uintptr_t map_view) {
        std::array<std::int32_t, 4> vp{};
        float o0[2] = {};
        float o1[2] = {};
        if (!read_bytes(map_view + o::kMapViewCentre, centre, sizeof(centre)) ||
            !read_bytes(map_view + o::kMapViewOrigin, o0, sizeof(o0)) ||
            !read_bytes(map_view + o::kMapViewOriginOffset, o1, sizeof(o1)) ||
            !read_bytes(map_view + o::kMapViewMatrix, m.data(), sizeof(m)) ||
            !read_bytes(s.viewport_rect, vp.data(), sizeof(vp))) {
            return false;
        }
        zoom = read<float>(map_view + o::kMapViewZoom).value_or(0.0f);
        float abs[2] = {};
        reinterpret_cast<AbsolutePositionFn>(s.absolute_position)(map_view, abs);
        const float rect[4] = {abs[0], abs[1], 0.0f, 0.0f};
        float px[4] = {};
        reinterpret_cast<UiRectToScreenFn>(s.ui_rect_to_screen)(map_view, px, rect);
        control[0] = px[0];
        control[1] = px[1];
        origin[0] = o0[0] + o1[0];
        origin[1] = o0[1] + o1[1];
        vw = static_cast<float>(vp[2] - vp[0]);
        vh = static_cast<float>(vp[3] - vp[1]);
        return zoom > 0.0f && vw > 0.0f && vh > 0.0f;
    }

    // A world point at terrain height h (positive up, as the centre's z),
    // in pixels.
    [[nodiscard]] Pt pixel(float wx, float wy, float h) const {
        const float rel[3] = {wx - centre[0], wy - centre[1], centre[2] - h};
        const float s = zoom * vh * o::kMapScale;
        float p[2] = {};
        for (int i = 0; i < 2; ++i) {
            p[i] = (rel[0] * m[i] + rel[1] * m[4 + i] + rel[2] * m[8 + i]) * s;
        }
        return {control[0] + origin[0] + p[0] * vw, control[1] + origin[1] + p[1] * vh};
    }
};

// ---- The marks' look ------------------------------------------------------

constexpr std::uint32_t kEdge = 0xE6120C0A;  // near black, as the game's icons' outlines
constexpr std::uint32_t kChestSeam = 0xD0120C0A;
constexpr std::uint32_t kInteractable = 0xFF72D8C4;  // teal
// A strongbox's encounter running: a ring around its icon, and one pulsing
// out of it every kPulseMs.
constexpr std::uint32_t kEncounter = 0xFFFF4A3A;  // red
constexpr std::uint64_t kPulseMs = 1200;
// A strongbox done: a box, greyed.
constexpr std::uint32_t kDoneBox = 0x99A39E94;
constexpr float kDoneBoxSize = 11.0f;

struct Look {
    std::uint32_t fill;
    float size;  // a monster's radius; a chest's width
};
// By rarity: normal, magic, rare, unique (the game's rarity colours; normal
// monsters small and a muted red, out of the way of the rest).
constexpr std::array<Look, 4> kMonster = {{
    {0xFFAE6A60, 2.8f},
    {0xFF7A8EFF, 4.3f},
    {0xFFF4D04A, 5.1f},
    {0xFFEE8A2E, 7.5f},
}};
constexpr std::array<Look, 4> kChest = {{
    {0xFFD3C7A6, 9.0f},
    {0xFF8C9BFF, 10.0f},
    {0xFFFFE97A, 11.0f},
    {0xFFEE8A2E, 13.0f},
}};

std::uint32_t with_opacity(std::uint32_t argb, float k) {
    const auto a = static_cast<std::uint32_t>(static_cast<float>(argb >> 24) * std::clamp(k, 0.0f, 1.0f));
    return (a << 24) | (argb & 0x00FFFFFFu);
}

std::uint32_t darker(std::uint32_t argb, float k) {
    const auto ch = [&](int shift) {
        return static_cast<std::uint32_t>(static_cast<float>((argb >> shift) & 0xFF) * k) << shift;
    };
    return (argb & 0xFF000000u) | ch(16) | ch(8) | ch(0);
}

std::vector<Pt> circle(float r) {
    const int n = std::clamp(static_cast<int>(r * 2.5f), 10, 24);
    std::vector<Pt> p(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
        p[static_cast<std::size_t>(i)] = {r * std::cos(a), r * std::sin(a)};
    }
    return p;
}

std::array<Pt, 4> diamond(float r) {
    return {{{0.0f, -r}, {r, 0.0f}, {0.0f, r}, {-r, 0.0f}}};
}

std::array<Pt, 4> box(float x0, float y0, float x1, float y1) {
    return {{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}};
}

// A monster: a dot by rarity, a unique a gem (a diamond with a light core).
void draw_monster(UiPen& pen, Pt at, const Shape& m, float scale) {
    const Look& look = kMonster[static_cast<std::size_t>(m.rarity)];
    std::uint32_t fill = look.fill;
    if (m.asleep) {
        fill = darker(fill, 0.55f);
    }
    fill = with_opacity(fill, m.opacity);
    const float r = look.size * scale;
    if (m.rarity == Rarity::Unique) {
        pen.shape(at, diamond(r), fill, 1.5f * scale, with_opacity(kEdge, m.opacity));
        pen.shape(at, diamond(r * 0.4f), with_opacity(m.asleep ? 0xFFB09070 : 0xFFFFE6B8, m.opacity),
                  0.0f, 0);
        return;
    }
    const float edge = m.rarity == Rarity::Normal ? 0.7f : 1.0f;
    pen.shape(at, circle(r), fill, 1.25f * scale, with_opacity(kEdge, m.opacity * edge));
}

// A box `size` wide with its lid's seam and latch.
void draw_box(UiPen& pen, Pt at, std::uint32_t fill, float size, float scale) {
    const float opacity = static_cast<float>(fill >> 24) / 255.0f;
    const float w = size * scale * 0.5f;
    const float h = w * 0.7f;
    pen.shape(at, box(-w, -h, w, h), fill, 1.25f * scale, with_opacity(kEdge, opacity));
    const float seam = -h + 2.0f * h * 0.38f;
    const float t = 0.75f * scale;
    const std::uint32_t seam_fill = with_opacity(kChestSeam, opacity);
    pen.shape(at, box(-w + 0.5f, seam - t, w - 0.5f, seam + t), seam_fill, 0.0f, 0);
    const float lw = std::max(1.2f * scale, 1.0f);
    pen.shape(at, box(-lw, seam - t, lw, seam + 2.6f * scale), seam_fill, 0.0f, 0);
}

// A chest: a box by rarity.
void draw_chest(UiPen& pen, Pt at, const Shape& m, float scale) {
    const Look& look = kChest[static_cast<std::size_t>(m.rarity)];
    draw_box(pen, at, look.fill, look.size, scale);
}

// A strongbox whose encounter runs: a ring around the game's icon and a
// pulse out of it (`phase` 0..1); one done: a greyed box where it was.
void draw_strongbox(UiPen& pen, Pt at, const Shape& m, float scale, float phase) {
    if (m.encounter == Encounter::Done) {
        draw_box(pen, at, kDoneBox, kDoneBoxSize, scale);
        return;
    }
    const float r = 11.0f * scale;
    pen.shape(at, circle(r), 0, 3.2f * scale, kEdge);
    pen.shape(at, circle(r), 0, 1.8f * scale, kEncounter);
    const float pr = r * (1.0f + phase);
    pen.shape(at, circle(pr), 0, 1.6f * scale, with_opacity(kEncounter, 1.0f - phase));
}

// Something to use (a lever, a door, ...): a ring, open in the middle.
void draw_interactable(UiPen& pen, Pt at, float scale) {
    const float r = 3.6f * scale;
    pen.shape(at, circle(r - 1.0f * scale), 0, 3.6f * scale, kEdge);
    pen.shape(at, circle(r - 0.4f * scale), 0, 1.6f * scale, kInteractable);
}

// ---- Danger ------------------------------------------------------------------

// Ground effects by kind: cold, fire, chaos, lightning, other.
constexpr std::array<std::uint32_t, 5> kGround = {
    0xFF7FC8FF, 0xFFFF7A2E, 0xFF5FD35A, 0xFFF2E85A, 0xFFE0506A};
constexpr float kGroundFill = 0.22f;   // opacity
constexpr float kGroundFade = 1.0f;    // seconds: it fades out over its last
// An attack under way: amber as it starts, red as it hits.
constexpr std::uint32_t kAttackStart = 0xFFFFB02E;
constexpr std::uint32_t kAttackHit = 0xFFFF2A1E;
constexpr std::uint32_t kReach = 0x59FFFFFF;  // a faint white ring
constexpr int kArcPoints = 28;  // within the pen's 32
constexpr float kTwoPi = 6.2831853f;

std::uint32_t mix(std::uint32_t a, std::uint32_t b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const auto ch = [&](int shift) {
        const float x = static_cast<float>((a >> shift) & 0xFF);
        const float y = static_cast<float>((b >> shift) & 0xFF);
        return static_cast<std::uint32_t>(x + (y - x) * t) << shift;
    };
    return ch(24) | ch(16) | ch(8) | ch(0);
}

// Shapes on the ground, in world units, projected as the map shows them:
// every point at the height `h` of where the shape stands.
struct Ground2Map {
    const Projection& proj;
    float h;
    Pt at;  // the anchor's pixel; points are relative to it

    Ground2Map(const Projection& p, float wx, float wy, float height)
        : proj(p), h(height), at(p.pixel(wx, wy, height)) {}
    [[nodiscard]] Pt operator()(float wx, float wy) const {
        const Pt q = proj.pixel(wx, wy, h);
        return {q.x - at.x, q.y - at.y};
    }
};

// A full circle of world radius r about (cx, cy).
std::vector<Pt> world_circle(const Ground2Map& g, float cx, float cy, float r) {
    std::vector<Pt> p(kArcPoints);
    for (int i = 0; i < kArcPoints; ++i) {
        const float a = kTwoPi * static_cast<float>(i) / kArcPoints;
        p[static_cast<std::size_t>(i)] = g(cx + r * std::cos(a), cy + r * std::sin(a));
    }
    return p;
}

// A sector (apex at (cx, cy), radius r, `angle` wide about `dir` radians),
// as one or two convex pieces (each at most half a turn).
std::vector<std::vector<Pt>> world_sector(const Ground2Map& g, float cx, float cy, float r,
                                          float dir, float angle) {
    const int pieces = angle > kTwoPi / 2.0f ? 2 : 1;
    std::vector<std::vector<Pt>> out;
    for (int k = 0; k < pieces; ++k) {
        const float a0 = dir - angle / 2.0f + angle * static_cast<float>(k) / pieces;
        const float span = angle / pieces;
        const int n = kArcPoints - 2;
        std::vector<Pt> p;
        p.push_back(g(cx, cy));
        for (int i = 0; i <= n; ++i) {
            const float a = a0 + span * static_cast<float>(i) / n;
            p.push_back(g(cx + r * std::cos(a), cy + r * std::sin(a)));
        }
        out.push_back(std::move(p));
    }
    return out;
}

void draw_ground(UiPen& pen, const Projection& proj, const GroundEffect& ge, float h, double now,
                 float scale) {
    const float cx = ge.x * o::kWorldPerGrid;
    const float cy = ge.y * o::kWorldPerGrid;
    const float r = ge.radius * o::kWorldPerGrid;
    const float left = static_cast<float>(ge.ends_at - now);
    const float k = std::clamp(left / kGroundFade, 0.0f, 1.0f);
    if (k <= 0.0f || r <= 0.0f) {
        return;
    }
    const std::uint32_t colour = kGround[static_cast<std::size_t>(ge.kind)];
    const Ground2Map g(proj, cx, cy, h);
    const auto outer = world_circle(g, cx, cy, r);
    if (ge.inner <= 0.0f) {
        pen.shape(g.at, outer, with_opacity(colour, kGroundFill * k), 1.2f * scale,
                  with_opacity(colour, 0.8f * k));
        return;
    }
    // A ring: its band as quads, and both edges.
    const auto inner = world_circle(g, cx, cy, ge.inner * o::kWorldPerGrid);
    for (std::size_t i = 0; i < outer.size(); ++i) {
        const std::size_t j = (i + 1) % outer.size();
        const std::array<Pt, 4> quad = {outer[i], outer[j], inner[j], inner[i]};
        pen.shape(g.at, quad, with_opacity(colour, kGroundFill * k), 0.0f, 0);
    }
    pen.shape(g.at, outer, 0, 1.2f * scale, with_opacity(colour, 0.8f * k));
    pen.shape(g.at, inner, 0, 1.2f * scale, with_opacity(colour, 0.8f * k));
}

// A melee damage pattern from the monster at (cx, cy) towards `dir`
// (radians), its length times `grow`: the convex pieces to draw; none for
// the shapes not drawn (hourglass, crescent).
std::vector<std::vector<Pt>> pattern_pieces(const Ground2Map& g, const Pattern& p, float cx,
                                            float cy, float dir, float grow) {
    const float len = p.length * grow;
    switch (p.shape) {
        case PatternShape::Rectangle: {
            const float ux = std::cos(dir), uy = std::sin(dir);
            const float w = p.width / 2.0f;
            return {{g(cx - uy * w, cy + ux * w), g(cx + ux * len - uy * w, cy + uy * len + ux * w),
                     g(cx + ux * len + uy * w, cy + uy * len - ux * w), g(cx + uy * w, cy - ux * w)}};
        }
        case PatternShape::Cone:
            return world_sector(g, cx, cy, len, dir, p.angle);
        case PatternShape::Circle:
            if (p.angle <= 0.0f || p.angle >= kTwoPi - 1e-3f) {
                return {world_circle(g, cx, cy, len)};
            }
            return world_sector(g, cx, cy, len, dir, p.angle);
        default:
            return {};
    }
}

void draw_attack(UiPen& pen, const Projection& proj, const Attack& a, float h, double now,
                 float scale) {
    const float left = static_cast<float>(a.hit_at - now);
    if (left <= 0.0f || a.wind_up <= 0.0f) {
        return;
    }
    const float progress = std::clamp(1.0f - left / a.wind_up, 0.0f, 1.0f);
    const std::uint32_t colour = mix(kAttackStart, kAttackHit, progress);
    const float cx = a.x * o::kWorldPerGrid;
    const float cy = a.y * o::kWorldPerGrid;
    const float ax = a.aim_x * o::kWorldPerGrid;
    const float ay = a.aim_y * o::kWorldPerGrid;
    const Ground2Map g(proj, cx, cy, h);
    if (a.melee) {
        const float dir = std::atan2(ay - cy, ax - cx);
        const auto whole = pattern_pieces(g, a.pattern, cx, cy, dir, 1.0f);
        if (!whole.empty()) {
            for (const auto& piece : whole) {
                pen.shape(g.at, piece, with_opacity(colour, 0.14f), 1.2f * scale,
                          with_opacity(colour, 0.75f));
            }
            for (const auto& piece : pattern_pieces(g, a.pattern, cx, cy, dir, progress)) {
                pen.shape(g.at, piece, with_opacity(colour, 0.35f), 0.0f, 0);
            }
            return;
        }
    }
    // A line to where it aims, and there a marker filling up.
    const Pt to = g(ax, ay);
    const float dx = to.x, dy = to.y;
    const float len = std::max(std::hypot(dx, dy), 1e-3f);
    const float nx = -dy / len * 0.9f * scale, ny = dx / len * 0.9f * scale;
    const std::array<Pt, 4> line = {Pt{nx, ny}, Pt{dx + nx, dy + ny}, Pt{dx - nx, dy - ny},
                                    Pt{-nx, -ny}};
    pen.shape(g.at, line, with_opacity(colour, 0.6f), 0.0f, 0);
    const Pt aim = {g.at.x + to.x, g.at.y + to.y};
    const float r = 7.0f * scale;
    pen.shape(aim, circle(r), with_opacity(colour, 0.15f), 1.6f * scale, colour);
    if (progress > 0.05f) {
        pen.shape(aim, circle(r * progress), with_opacity(colour, 0.85f), 0.0f, 0);
    }
}

// The large map's and the corner's MapViews, 0 each when unreadable.
std::array<uintptr_t, 2> map_views() {
    const Roots r = read_roots();
    if (r.ui_root == 0) {
        return {};
    }
    const uintptr_t maps = read_ptr(r.ui_root + o::kUiRootMaps);
    return {read_ptr(maps + o::kMapsLarge), read_ptr(maps + o::kMapsCorner)};
}

}  // namespace

const MapSites* map_sites(std::string* why) {
    static std::optional<MapSites> found;
    if (found) {
        return &*found;
    }
    if (image().timestamp != o::kBuild) {
        *why = std::format("the game is build 0x{:08x}, the offsets are of 0x{:08x}",
                           image().timestamp, o::kBuild);
        return nullptr;
    }
    MapSites s;
    const auto fn = [&](std::string_view aob, uintptr_t* at, const char* name) {
        std::string w;
        const auto hit = find_unique(aob, &w);
        if (!hit) {
            *why += std::string(name) + ": " + w + "; ";
            return false;
        }
        *at = *hit;
        return true;
    };
    // A function by its call at a site: rel32 at disp, the call ending len on.
    const auto called = [&](std::string_view aob, std::uint32_t disp, std::uint32_t len,
                            uintptr_t* at, const char* name) {
        uintptr_t site = 0;
        if (!fn(aob, &site, name)) {
            return false;
        }
        const auto t = rip_target(site, disp, len);
        if (!t) {
            *why += std::string(name) + ": its site is unreadable; ";
            return false;
        }
        *at = *t;
        return true;
    };
    bool ok = called(o::kFlushRevealsSiteAob, o::kCallDisp, o::kCallLen, &s.flush_reveals,
                     "flush_reveals");
    ok = fn(o::kControlAbsolutePositionAob, &s.absolute_position, "get_absolute_position") && ok;
    ok = fn(o::kControlUiRectToScreenAob, &s.ui_rect_to_screen, "ui_rect_to_screen") && ok;
    ok = fn(o::kRenderRevealAob, &s.render_reveal, "render_reveal") && ok;
    ok = called(o::kMinimapIconsGetSiteAob, o::kCallDisp, o::kCallLen, &s.minimap_icons_get,
                "dat_get_MinimapIcons_loaded") &&
         ok;
    ok = called(o::kMapIconsGrowSiteAob, o::kMapIconsGrowSiteDisp, o::kMapIconsGrowSiteLen,
                &s.icons_grow, "map icons grow") &&
         ok;
    ok = called(o::kHeightAtWorldSiteAob, o::kCallDisp, o::kCallLen, &s.height_at_world,
                "get_height_at_world") &&
         ok;
    uintptr_t viewport = 0;
    if (called(o::kViewportRectAob, o::kViewportRectSiteDisp, o::kViewportRectSiteLen, &viewport,
               "g_ui_viewport_rect")) {
        s.viewport_rect = viewport - o::kViewportRectSiteField;
    } else {
        ok = false;
    }
    s.map_view_draw = read_ptr(image().base + o::kVtMapView + o::kMapViewDrawSlot * 8);
    if (rva(s.map_view_draw) == 0) {
        *why += "MapView's vtable slot is not code of the game; ";
        ok = false;
    }
    if (!ok) {
        return nullptr;
    }
    found = s;
    return &*found;
}

MapOptions& map_options() {
    static MapOptions options;
    return options;
}

void publish_map_marks(const Scene& scene) {
    auto marks = std::make_shared<Marks>();
    if (scene.ok) {
        for (const Mark& m : scene.marks) {
            const float x = m.x * o::kWorldPerGrid;
            const float y = m.y * o::kWorldPerGrid;
            if (m.kind == MarkKind::Icon || (m.kind == MarkKind::Strongbox && !m.icon_hidden)) {
                marks->icons.push_back({m.name, x, y});
            }
            if (m.kind == MarkKind::Icon ||
                (m.kind == MarkKind::Strongbox && m.encounter == Encounter::Ready)) {
                continue;
            }
            Shape s;
            s.kind = m.kind == MarkKind::Monster     ? Shape::Kind::Monster
                     : m.kind == MarkKind::Chest     ? Shape::Kind::Chest
                     : m.kind == MarkKind::Strongbox ? Shape::Kind::Strongbox
                                                     : Shape::Kind::Interactable;
            s.rarity = m.rarity;
            s.encounter = m.encounter;
            s.asleep = m.kind == MarkKind::Monster && !m.active;
            s.x = x;
            s.y = y;
            s.reach = m.reach * o::kWorldPerGrid;
            if (m.moves && m.unseen_s > 0.0f) {
                s.opacity = kLastSeenOpacity * (1.0f - m.unseen_s / kLastSeenFor);
            }
            marks->shapes.push_back(s);
        }
        // Drawn in order: interactables, chests, monsters, the rarer over the rest.
        std::ranges::stable_sort(marks->shapes, [](const Shape& a, const Shape& b) {
            return std::pair{a.kind, a.rarity} < std::pair{b.kind, b.rarity};
        });
        marks->grounds = scene.grounds;
        marks->attacks = scene.attacks;
    }
    const std::lock_guard lock(g_marks_mutex);
    g_marks = std::move(marks);
}

bool map_zoom_wheel(int delta) {
    const std::uint64_t now = GetTickCount64();
    for (ZoomInput& z : g_zoom) {
        if (now - z.drawn_ms.load() > kDrawnWithinMs) {
            continue;
        }
        const float steps = static_cast<float>(delta) / static_cast<float>(WHEEL_DELTA);
        const float f = z.factor.load() * std::pow(kZoomStep, steps);
        z.factor.store(std::clamp(f, kZoomMin, kZoomMax));
        return true;
    }
    return false;
}

bool GameMap::find_sites() {
    if (sites_ != nullptr && ui_ != nullptr) {
        return true;
    }
    std::string why;
    sites_ = map_sites(&why);
    ui_ = ui_sites(&why);
    if (sites_ == nullptr || ui_ == nullptr) {
        if (!logged_sites_) {
            logged_sites_ = true;
            auto e = events().event("game_map");
            e.add("ok", false).add("why", why);
            events().write(std::move(e));
        }
        return false;
    }
    return true;
}

bool GameMap::read_icon_table() {
    if (icon_rows_ != 0 || icon_table_bad_) {
        return icon_rows_ != 0;
    }
    uintptr_t resource = 0;
    reinterpret_cast<DatGetFn>(sites_->minimap_icons_get)(&resource);  // keeps its reference
    const uintptr_t table = read_ptr(resource + o::kDatResourceTable);
    const uintptr_t begin = read_ptr(table);
    const uintptr_t end = read_ptr(table + 8);
    const uintptr_t size = o::kMinimapIconsRowSize;
    auto e = events().event("game_map_icons");
    if (begin == 0 || end <= begin || (end - begin) % size != 0 ||
        (end - begin) / size > kMaxIconRows) {
        icon_table_bad_ = true;
        e.add("ok", false).add("why", "MinimapIcons is not a table of 42-byte rows");
        e.hex("resource", resource).hex("begin", begin).hex("end", end);
        events().write(std::move(e));
        return false;
    }
    const auto count = static_cast<std::uint32_t>((end - begin) / size);
    for (std::uint32_t i = 0; i < count; ++i) {
        const uintptr_t row = begin + i * size;
        if (auto id = read_wcstr(read_ptr(row), 96)) {
            icon_ids_.emplace(std::move(*id), Row{i, row});
        }
    }
    icon_rows_ = begin;
    e.add("ok", true).add("rows", count);
    events().write(std::move(e));
    return true;
}

void GameMap::after_flush(uintptr_t minimap, uintptr_t context) {
    if (!find_sites()) {
        return;
    }
    std::array<std::uint8_t, 3> flags{};
    const bool readable = read_bytes(minimap + o::kMinimapFlags, flags.data(), flags.size());
    const auto bounded = read<std::uint8_t>(minimap + o::kMinimapBounded);
    const auto cols = read<std::int32_t>(minimap + o::kMinimapTiles);
    const auto rows = read<std::int32_t>(minimap + o::kMinimapTiles + 4);
    if (read_ptr(minimap + o::kMinimapReady) == 0 || !readable || !bounded || !cols || !rows ||
        flags[0] != 0 || flags[1] != 0 || flags[2] != 0 || *bounded != 0) {
        return;
    }
    const float reveal[4] = {-kFloorDistance * kFloorRadius, static_cast<float>(*rows) / 2.0f,
                             kFloorRadius, 0.0f};
    reinterpret_cast<RenderRevealFn>(sites_->render_reveal)(minimap, context, reveal, kFloorRadius);
    if (!logged_floor_.exchange(true)) {
        auto e = events().event("game_map_floor");
        e.hex("minimap", minimap).add("cols", *cols).add("rows", *rows).add("floor", kFloor);
        events().write(std::move(e));
    }
}

void GameMap::before_draw(uintptr_t map_view) {
    const auto views = map_views();
    for (std::size_t i = 0; i < views.size(); ++i) {
        if (views[i] != map_view || map_view == 0) {
            continue;
        }
        g_zoom[i].drawn_ms.store(GetTickCount64());
        Zoom& z = zoom_[i];
        auto* field = reinterpret_cast<float*>(map_view + o::kMapViewZoom);
        const float now = *field;
        if (z.view != map_view || now != z.set) {
            // A new map, or the game set its zoom since.
            z.view = map_view;
            z.game = now;
        }
        z.set = z.game * g_zoom[i].factor.load();
        *field = z.set;
    }
}

void GameMap::after_draw(uintptr_t map_view) {
    if (!find_sites() || map_view == 0) {
        return;
    }
    const auto views = map_views();
    const bool large = views[0] == map_view;
    if (!large && views[1] != map_view) {
        return;
    }
    const uintptr_t world = read_roots().world;
    std::shared_ptr<const Marks> marks;
    {
        const std::lock_guard lock(g_marks_mutex);
        marks = g_marks;
    }
    if (marks == nullptr || world == 0) {
        return;
    }
    const uintptr_t tile_map = world + o::kWorldTileMap;
    const auto height = [&](float x, float y) {
        const float at[2] = {x, y};
        return reinterpret_cast<HeightAtWorldFn>(sites_->height_at_world)(tile_map, at);
    };

    // The game's icons ahead of time: the game's own entry shown over the
    // unexplored, else one of ours.
    if (!marks->icons.empty() && read_icon_table()) {
        const bool large_sizes = read<std::uint8_t>(map_view + o::kMapViewIconSizes).value_or(0) != 0;
        const uintptr_t vec = map_view + o::kMapViewIcons;
        const uintptr_t begin = read_ptr(vec);
        const uintptr_t games_end = read_ptr(vec + 8);
        const std::size_t games =
            begin != 0 && games_end > begin ? (games_end - begin) / o::kMapIconSize : 0;
        for (const Icon& icon : marks->icons) {
            const auto it = icon_ids_.find(icon.id);
            if (it == icon_ids_.end()) {
                if (logged_missing_.find(icon.id + ";") == std::string::npos) {
                    logged_missing_ += icon.id + ";";
                    auto e = events().event("game_map_icons");
                    e.add("ok", false).add("why", "no MinimapIcons row").add("id", icon.id);
                    events().write(std::move(e));
                }
                continue;
            }
            MapIcon* own = nullptr;
            for (std::size_t i = 0; i < games; ++i) {
                auto* g = reinterpret_cast<MapIcon*>(read_ptr(vec) + i * o::kMapIconSize);
                if (g->row == it->second.index &&
                    std::hypot(g->world[0] - icon.x, g->world[1] - icon.y) < kSameIconWithin) {
                    own = g;
                    break;
                }
            }
            if (own != nullptr) {
                own->see_all = 1;
                continue;
            }
            MapIcon entry;
            entry.row = it->second.index;
            entry.world[0] = icon.x;
            entry.world[1] = icon.y;
            entry.world[2] = height(icon.x, icon.y);
            entry.pixels = static_cast<float>(
                read<std::int32_t>(it->second.row + (large_sizes ? o::kMinimapIconsLargePixels
                                                                 : o::kMinimapIconsCornerPixels))
                    .value_or(16));
            entry.clip = 1;
            entry.see_all = 1;
            const uintptr_t end = read_ptr(vec + 8);
            if (end + sizeof(entry) <= read_ptr(vec + 16)) {
                std::memcpy(reinterpret_cast<void*>(end), &entry, sizeof(entry));
                *reinterpret_cast<uintptr_t*>(vec + 8) = end + sizeof(entry);
            } else {
                reinterpret_cast<IconsGrowFn>(sites_->icons_grow)(vec, end, &entry);
            }
        }
    }

    // Our shapes, on the large map (the corner map would need them clipped).
    if (!large) {
        return;
    }
    Projection proj;
    if (!proj.read_from(*sites_, map_view)) {
        return;
    }
    const float scale = proj.vh / kBaseHeight;
    const float margin = 20.0f * scale;
    const float phase =
        static_cast<float>(GetTickCount64() % kPulseMs) / static_cast<float>(kPulseMs);
    UiPen pen;
    if (!pen.open(*ui_)) {
        return;
    }
    const MapOptions& options = map_options();
    const double now = scene_clock();
    const auto on_screen = [&](Pt at, float r) {
        return at.x > -r && at.y > -r && at.x < proj.vw + r && at.y < proj.vh + r;
    };
    if (options.grounds.load()) {
        for (const GroundEffect& ge : marks->grounds) {
            const float x = ge.x * o::kWorldPerGrid, y = ge.y * o::kWorldPerGrid;
            const float h = height(x, y);
            if (on_screen(proj.pixel(x, y, h), proj.vh)) {
                draw_ground(pen, proj, ge, h, now, scale);
            }
        }
    }
    if (options.reach.load()) {
        for (const Shape& m : marks->shapes) {
            if (m.kind != Shape::Kind::Monster || m.reach <= 0.0f || m.opacity < 1.0f) {
                continue;
            }
            const float h = height(m.x, m.y);
            if (!on_screen(proj.pixel(m.x, m.y, h), proj.vh)) {
                continue;
            }
            const Ground2Map g(proj, m.x, m.y, h);
            pen.shape(g.at, world_circle(g, m.x, m.y, m.reach), 0, 1.0f * scale, kReach);
        }
    }
    for (const Shape& m : marks->shapes) {
        if (m.opacity <= 0.0f) {
            continue;
        }
        const Pt at = proj.pixel(m.x, m.y, height(m.x, m.y));
        if (at.x < -margin || at.y < -margin || at.x > proj.vw + margin || at.y > proj.vh + margin) {
            continue;
        }
        switch (m.kind) {
            case Shape::Kind::Monster:
                draw_monster(pen, at, m, scale);
                break;
            case Shape::Kind::Chest:
                draw_chest(pen, at, m, scale);
                break;
            case Shape::Kind::Strongbox:
                draw_strongbox(pen, at, m, scale, phase);
                break;
            case Shape::Kind::Interactable:
                draw_interactable(pen, at, scale);
                break;
        }
    }
    if (options.attacks.load()) {
        for (const Attack& a : marks->attacks) {
            const float x = a.x * o::kWorldPerGrid, y = a.y * o::kWorldPerGrid;
            const float h = height(x, y);
            if (on_screen(proj.pixel(x, y, h), proj.vh)) {
                draw_attack(pen, proj, a, h, now, scale);
            }
        }
    }
    pen.close();
}

void GameMap::unload() {
    const auto views = map_views();
    auto e = events().event("game_map_unload");
    for (std::size_t i = 0; i < views.size(); ++i) {
        Zoom& z = zoom_[i];
        if (z.view == 0 || views[i] != z.view) {
            continue;
        }
        auto* field = reinterpret_cast<float*>(z.view + o::kMapViewZoom);
        if (*field == z.set) {
            *field = z.game;
        }
        e.add(i == 0 ? "large" : "corner", z.game);
    }
    events().write(std::move(e));
}

}  // namespace poe2::game
