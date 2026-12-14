#include "game/danger.hpp"

#include "game/offsets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <utility>

namespace poe2::game {
namespace {

namespace o = off;

using HeightAtWorldFn = float (*)(std::uintptr_t tile_map, const float* world);

std::mutex g_mutex;
std::shared_ptr<const Danger> g_danger = std::make_shared<Danger>();

// Ground effects by kind: cold, fire, chaos, lightning, other.
constexpr std::array<std::uint32_t, 5> kGround = {0xFF7FC8FF, 0xFFFF7A2E, 0xFF5FD35A, 0xFFF2E85A,
                                                  0xFFE0506A};
constexpr float kGroundFill = 0.22f;  // opacity
constexpr float kGroundFade = 1.0f;   // seconds: it fades out over its last
// An attack under way: amber as it starts, red as it hits.
constexpr std::uint32_t kAttackStart = 0xFFFFB02E;
constexpr std::uint32_t kAttackHit = 0xFFFF2A1E;
constexpr std::uint32_t kReach = 0x59FFFFFF;  // a faint white ring
// A projectile: how far ahead it is drawn (seconds), and its colour.
constexpr float kProjectileAhead = 1.0f;
constexpr std::uint32_t kProjectile = 0xFFFF5A3C;
constexpr int kArcPoints = 28;                // within the pen's 32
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

// A point on the ground, world units.
struct W {
    float x;
    float y;
};
using Poly = std::vector<W>;

// A convex polygon, projected and filled: each point on the ground at the
// terrain's height there, or all at `flat` when given; nothing when a point
// of it does not show.
void lay(UiPen& pen, const Surface& s, const Poly& poly, std::uint32_t fill, float rim,
         std::uint32_t edge, std::optional<float> flat = std::nullopt) {
    std::array<Pt, 32> pts{};
    if (poly.size() < 3 || poly.size() > pts.size()) {
        return;
    }
    const auto at = [&](const W& w) {
        return flat ? s.project(w.x, w.y, *flat) : s.ground(w.x, w.y);
    };
    const auto first = at(poly[0]);
    if (!first) {
        return;
    }
    for (std::size_t i = 0; i < poly.size(); ++i) {
        const auto p = at(poly[i]);
        if (!p) {
            return;
        }
        pts[i] = {p->x - first->x, p->y - first->y};
    }
    pen.shape(*first, std::span<const Pt>(pts.data(), poly.size()), fill, rim, edge);
}

// A full circle of world radius r about (cx, cy).
Poly circle(float cx, float cy, float r) {
    Poly p(kArcPoints);
    for (int i = 0; i < kArcPoints; ++i) {
        const float a = kTwoPi * static_cast<float>(i) / kArcPoints;
        p[static_cast<std::size_t>(i)] = {cx + r * std::cos(a), cy + r * std::sin(a)};
    }
    return p;
}

// A sector (apex at (cx, cy), radius r, `angle` wide about `dir` radians),
// as one or two convex pieces (each at most half a turn).
std::vector<Poly> sector(float cx, float cy, float r, float dir, float angle) {
    const int pieces = angle > kTwoPi / 2.0f ? 2 : 1;
    std::vector<Poly> out;
    for (int k = 0; k < pieces; ++k) {
        const float a0 = dir - angle / 2.0f + angle * static_cast<float>(k) / pieces;
        const float span = angle / pieces;
        const int n = kArcPoints - 2;
        Poly p;
        p.push_back({cx, cy});
        for (int i = 0; i <= n; ++i) {
            const float a = a0 + span * static_cast<float>(i) / n;
            p.push_back({cx + r * std::cos(a), cy + r * std::sin(a)});
        }
        out.push_back(std::move(p));
    }
    return out;
}

// An attack's shape from (cx, cy) towards `dir` (radians), its length times
// `grow`: the convex pieces to draw; none for the shapes not drawn
// (hourglass, crescent).
std::vector<Poly> pattern_pieces(const Pattern& p, float cx, float cy, float dir, float grow) {
    const float len = p.length * grow;
    switch (p.shape) {
        case PatternShape::Rectangle: {
            const float ux = std::cos(dir), uy = std::sin(dir);
            const float w = p.width / 2.0f;
            return {{{cx - uy * w, cy + ux * w},
                     {cx + ux * len - uy * w, cy + uy * len + ux * w},
                     {cx + ux * len + uy * w, cy + uy * len - ux * w},
                     {cx + uy * w, cy - ux * w}}};
        }
        case PatternShape::Cone:
            return sector(cx, cy, len, dir, p.angle);
        case PatternShape::Circle:
            if (p.angle <= 0.0f || p.angle >= kTwoPi - 1e-3f) {
                return {circle(cx, cy, len)};
            }
            return sector(cx, cy, len, dir, p.angle);
        default:
            return {};
    }
}

void draw_ground(UiPen& pen, const Surface& s, const GroundEffect& ge, double now) {
    const float cx = ge.x * o::kWorldPerGrid;
    const float cy = ge.y * o::kWorldPerGrid;
    const float r = ge.radius * o::kWorldPerGrid;
    const float left = static_cast<float>(ge.ends_at - now);
    const float k = std::clamp(left / kGroundFade, 0.0f, 1.0f);
    if (k <= 0.0f || r <= 0.0f) {
        return;
    }
    const float scale = s.scale();
    const std::uint32_t colour = kGround[static_cast<std::size_t>(ge.kind)];
    const Poly outer = circle(cx, cy, r);
    if (ge.inner <= 0.0f) {
        lay(pen, s, outer, with_opacity(colour, kGroundFill * k), 1.2f * scale,
            with_opacity(colour, 0.8f * k));
        return;
    }
    // A ring: its band as quads, and both edges.
    const Poly inner = circle(cx, cy, ge.inner * o::kWorldPerGrid);
    for (std::size_t i = 0; i < outer.size(); ++i) {
        const std::size_t j = (i + 1) % outer.size();
        lay(pen, s, {outer[i], outer[j], inner[j], inner[i]}, with_opacity(colour, kGroundFill * k),
            0.0f, 0);
    }
    lay(pen, s, outer, 0, 1.2f * scale, with_opacity(colour, 0.8f * k));
    lay(pen, s, inner, 0, 1.2f * scale, with_opacity(colour, 0.8f * k));
}

void draw_attack(UiPen& pen, const Surface& s, const Attack& a, double now) {
    const float left = static_cast<float>(a.hit_at - now);
    // Fading out once past its hit (or no longer read).
    const float fade =
        std::clamp(static_cast<float>((a.shown_until - now) / kAttackFade), 0.0f, 1.0f);
    if (fade <= 0.0f) {
        return;
    }
    const auto with = [&](std::uint32_t c, float opacity) { return with_opacity(c, opacity * fade); };
    const float scale = s.scale();
    // Whole while it hits, or when its start was not seen.
    const float progress =
        left <= 0.0f || a.wind_up <= 0.0f ? 1.0f : std::clamp(1.0f - left / a.wind_up, 0.0f, 1.0f);
    const std::uint32_t colour = mix(kAttackStart, kAttackHit, progress);
    const float cx = a.x * o::kWorldPerGrid;
    const float cy = a.y * o::kWorldPerGrid;
    const float ax = a.aim_x * o::kWorldPerGrid;
    const float ay = a.aim_y * o::kWorldPerGrid;
    if (a.shaped) {
        const float dir = std::atan2(ay - cy, ax - cx);
        const auto whole = pattern_pieces(a.pattern, cx, cy, dir, 1.0f);
        if (!whole.empty()) {
            for (const Poly& piece : whole) {
                lay(pen, s, piece, with(colour, 0.14f), 1.2f * scale, with(colour, 0.75f));
            }
            for (const Poly& piece : pattern_pieces(a.pattern, cx, cy, dir, progress)) {
                lay(pen, s, piece, with(colour, 0.35f), 0.0f, 0);
            }
            return;
        }
    }
    // A line to where it aims, and there a marker filling up.
    const auto from = s.ground(cx, cy);
    const auto to = s.ground(ax, ay);
    if (!from || !to) {
        return;
    }
    const float dx = to->x - from->x, dy = to->y - from->y;
    const float len = std::max(std::hypot(dx, dy), 1e-3f);
    const float nx = -dy / len * 0.9f * scale, ny = dx / len * 0.9f * scale;
    const std::array<Pt, 4> line = {Pt{nx, ny}, Pt{dx + nx, dy + ny}, Pt{dx - nx, dy - ny},
                                    Pt{-nx, -ny}};
    pen.shape(*from, line, with(colour, 0.6f), 0.0f, 0);
    const float r = 7.0f * scale;
    pen.shape(*to, circle_points(r), with(colour, 0.15f), 1.6f * scale, with(colour, 1.0f));
    if (progress > 0.05f) {
        pen.shape(*to, circle_points(r * progress), with(colour, 0.85f), 0.0f, 0);
    }
}

// A projectile: a corridor its width from where it is to where it will be
// in kProjectileAhead, fading out ahead, and its head.
void draw_projectile(UiPen& pen, const Surface& s, const Projectile& p) {
    const float speed = std::hypot(p.vx, p.vy);
    if (speed <= 0.0f) {
        return;
    }
    const float w = std::max(p.radius, 0.5f) * o::kWorldPerGrid;
    const float ux = p.vx / speed, uy = p.vy / speed;
    const float x = p.x * o::kWorldPerGrid, y = p.y * o::kWorldPerGrid;
    const float len = speed * kProjectileAhead * o::kWorldPerGrid;
    constexpr int kSteps = 4;
    for (int i = 0; i < kSteps; ++i) {
        const float a = len * static_cast<float>(i) / kSteps;
        const float b = len * static_cast<float>(i + 1) / kSteps;
        const float k = 1.0f - static_cast<float>(i) / kSteps;
        lay(pen, s,
            {{x + ux * a - uy * w, y + uy * a + ux * w},
             {x + ux * b - uy * w, y + uy * b + ux * w},
             {x + ux * b + uy * w, y + uy * b - ux * w},
             {x + ux * a + uy * w, y + uy * a - ux * w}},
            with_opacity(kProjectile, 0.3f * k), 0.0f, 0);
    }
    lay(pen, s, circle(x, y, w), with_opacity(kProjectile, 0.8f), 1.2f * s.scale(),
        with_opacity(0xFF120C0A, 0.8f));
}

// Whether a shape standing at world (x, y) may show: its anchor within a
// view's height of the view.
bool in_view(const Surface& s, float x, float y) {
    const auto at = s.ground(x, y);
    return at && s.near_view(*at, s.height());
}

}  // namespace

DangerOptions& danger_options() {
    static DangerOptions options;
    return options;
}

void publish_danger(const Scene& scene) {
    auto d = std::make_shared<Danger>();
    if (scene.ok) {
        d->grounds = scene.grounds;
        d->attacks = scene.attacks;
        d->projectiles = scene.projectiles;
        for (const Mark& m : scene.marks) {
            if (m.kind == MarkKind::Monster && m.reach > 0.0f && m.unseen_s <= 0.0f) {
                d->reaches.push_back(
                    {m.x * o::kWorldPerGrid, m.y * o::kWorldPerGrid, m.reach * o::kWorldPerGrid});
            }
        }
    }
    const std::lock_guard lock(g_mutex);
    g_danger = std::move(d);
}

std::shared_ptr<const Danger> danger() {
    const std::lock_guard lock(g_mutex);
    return g_danger;
}

float Terrain::height(float wx, float wy) const {
    const float at[2] = {wx, wy};
    return reinterpret_cast<HeightAtWorldFn>(height_at_world)(tile_map, at);
}

void draw_danger_under(UiPen& pen, const Surface& s, const Danger& danger,
                       const DangerOptions& options) {
    const double now = scene_clock();
    if (options.grounds.load()) {
        for (const GroundEffect& ge : danger.grounds) {
            if (in_view(s, ge.x * o::kWorldPerGrid, ge.y * o::kWorldPerGrid)) {
                draw_ground(pen, s, ge, now);
            }
        }
    }
    if (options.reach.load()) {
        for (const Reach& r : danger.reaches) {
            if (in_view(s, r.x, r.y)) {
                lay(pen, s, circle(r.x, r.y, r.radius), 0, 1.0f * s.scale(), kReach,
                    s.ground_height(r.x, r.y));
            }
        }
    }
}

void draw_danger_over(UiPen& pen, const Surface& s, const Danger& danger,
                      const DangerOptions& options) {
    if (options.attacks.load()) {
        const double now = scene_clock();
        for (const Attack& a : danger.attacks) {
            if (in_view(s, a.x * o::kWorldPerGrid, a.y * o::kWorldPerGrid)) {
                draw_attack(pen, s, a, now);
            }
        }
    }
    if (options.projectiles.load()) {
        for (const Projectile& p : danger.projectiles) {
            if (in_view(s, p.x * o::kWorldPerGrid, p.y * o::kWorldPerGrid)) {
                draw_projectile(pen, s, p);
            }
        }
    }
}

}  // namespace poe2::game
