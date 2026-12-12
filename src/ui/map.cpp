#include "ui/map.hpp"

#include "game/offsets.hpp"
#include "imgui.h"
#include "imgui_internal.h"
#include "ui/marks.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <unordered_map>
#include <vector>

namespace poe2::ui {
namespace {

using game::Explored;
using game::Mark;
using game::MarkKind;
using game::Scene;
using game::WalkGrid;

// ---- Options ------------------------------------------------------------------

enum class Layout : int { Window = 0, Overlay = 1 };
constexpr int kLayouts = 2;

enum class Turn : int {
    North = 0,        // the grid fixed, +y up
    Perspective = 1,  // as the game draws the ground about the player
};

enum class Wall : int {
    Solid = 0,
    Dashed = 1,  // dashes of the wall colour and the halo colour in turn
};

// What one layout looks like.
struct Look {
    float zoom = 1.0f;      // a multiple of the zoom that fits the area
    float backdrop = 0.6f;  // the dark ground behind the map
    float fill = 0.45f;     // walkable ground
    float outline = 0.9f;   // walls
    float marks = 1.0f;     // marks and the player
    Turn turn = Turn::Perspective;
    int fill_rgb = 0x1CA024;  // the ground furthest from walls, darker nearer
    int outline_rgb = 0x9EC89E;
    float outline_width = 1.5f;
    float mark_size = 1.0f;
    // For the map to stand out of whatever the game draws beneath it: a dark
    // casing under walls, marks, labels and the player.
    float halo = 0.6f;
    float halo_width = 1.0f;  // px beyond each side
    int halo_rgb = 0x000000;
    Wall wall = Wall::Solid;
    float dash_px = 10.0f;
    // How far the walls swing towards the halo colour and back, every
    // kPulsePeriod seconds.
    float pulse = 0.0f;
    // Walls and ground not yet explored, as a part of their opacity.
    float unexplored = 0.35f;
    // A monster or player the game no longer holds, where it was last seen:
    // as a part of its opacity, fading out over game::kLastSeenFor.
    float last_seen = 0.5f;
};

constexpr double kPulsePeriod = 1.6;

struct Options {
    bool show = false;
    Layout layout = Layout::Overlay;
    Look looks[kLayouts] = {
        {.backdrop = 0.6f, .fill = 0.45f, .outline = 0.9f},
        {.backdrop = 0.0f, .fill = 0.0f, .outline = 0.8f},
    };
    bool border = true;

    Look& look() { return looks[static_cast<int>(layout)]; }
};

Options g_opts;

constexpr const char* kWindow = "map##poe2";
constexpr const char* kOverlayWindow = "map overlay##poe2";
constexpr float kZoomMin = 0.25f;
constexpr float kZoomMax = 64.0f;
// The most pixels a cell may take.
constexpr float kMaxCellPx = 24.0f;

// rgb with each channel scaled by k (0..1).
int scaled(int rgb, float k) {
    const auto ch = [&](int shift) { return static_cast<int>(((rgb >> shift) & 0xFF) * k); };
    return ch(16) << 16 | ch(8) << 8 | ch(0);
}

// a towards b by t (0..1).
int mixed(int a, int b, float t) {
    const auto ch = [&](int shift) {
        const float x = static_cast<float>((a >> shift) & 0xFF);
        const float y = static_cast<float>((b >> shift) & 0xFF);
        return static_cast<int>(x + (y - x) * t + 0.5f);
    };
    return ch(16) << 16 | ch(8) << 8 | ch(0);
}

// color with its alpha scaled by k (0..1).
ImU32 faded(ImU32 color, float k) {
    const auto a = static_cast<ImU32>(((color >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(k, 0.0f, 1.0f));
    return (color & ~IM_COL32_A_MASK) | a << IM_COL32_A_SHIFT;
}

// ---- Terrain (poe-re's) ---------------------------------------------------------

// Level L draws blocks of 2^L cells a side, each as deep as its deepest cell,
// so narrow passages stay open when zoomed out.
constexpr int kMaxTerrainLevel = 5;

struct Blocks {
    int step = 1;
    int cols = 0;
    int rows = 0;
    std::vector<std::uint8_t> nibble;

    [[nodiscard]] std::uint8_t at(int x, int y) const {
        if (x < 0 || y < 0 || x >= cols || y >= rows) {
            return 0;
        }
        return nibble[static_cast<std::size_t>(y) * static_cast<std::size_t>(cols) +
                      static_cast<std::size_t>(x)];
    }
};

Blocks blocks(const WalkGrid& walk, int level) {
    Blocks b;
    b.step = 1 << level;
    b.cols = (walk.width + b.step - 1) / b.step;
    b.rows = (walk.height + b.step - 1) / b.step;
    b.nibble.assign(static_cast<std::size_t>(b.cols) * static_cast<std::size_t>(b.rows), 0);
    for (int y = 0; y < walk.height; ++y) {
        auto* row =
            &b.nibble[static_cast<std::size_t>(y / b.step) * static_cast<std::size_t>(b.cols)];
        for (int x = 0; x < walk.width; ++x) {
            auto& n = row[x / b.step];
            n = (std::max)(n, walk.nibble(x, y));
        }
    }
    return b;
}

// Walkable terrain as axis-aligned rectangles of one nibble class, merged
// across rows.
struct TerrainRect {
    std::int32_t x;
    std::int32_t y;
    std::int32_t w;
    std::int32_t h;
    std::uint8_t n;
};

// No rectangle spans more than a tile's worth of blocks (at least one) either
// way, so that one sample of what is explored stands for all of it.
std::vector<TerrainRect> fill_mesh(const Blocks& b) {
    std::vector<TerrainRect> mesh;
    const int step = b.step;
    const int span = (std::max)(1, game::off::kCellsPerTile / step);
    // Indices into mesh of the rectangles still growing from the row above.
    std::vector<std::size_t> open;
    std::vector<std::size_t> next;
    for (int cy = 0; cy < b.rows; ++cy) {
        next.clear();
        std::size_t o = 0;
        int cx = 0;
        while (cx < b.cols) {
            const std::uint8_t n = b.at(cx, cy);
            int end = cx + 1;
            while (end < b.cols && end - cx < span && b.at(end, cy) == n) {
                ++end;
            }
            if (n != 0) {
                while (o < open.size() && mesh[open[o]].x < cx * step) {
                    ++o;
                }
                if (o < open.size() && mesh[open[o]].x == cx * step &&
                    mesh[open[o]].w == (end - cx) * step && mesh[open[o]].n == n &&
                    mesh[open[o]].h < span * step) {
                    mesh[open[o]].h += step;
                    next.push_back(open[o]);
                } else {
                    mesh.push_back({cx * step, cy * step, (end - cx) * step, step, n});
                    next.push_back(mesh.size() - 1);
                }
            }
            cx = end;
        }
        open.swap(next);
    }
    return mesh;
}

// A closed outline of walkable terrain, in grid coordinates.
struct Contour {
    std::vector<ImVec2> pts;
    float x0;
    float y0;
    float x1;
    float y1;
};

struct HalfPoint {
    int x;
    int y;
    bool operator==(const HalfPoint&) const = default;
};

// Douglas-Peucker over pts[first..last]: marks the points to keep.
void simplify(const std::vector<HalfPoint>& pts,
              std::size_t first,
              std::size_t last,
              float eps,
              std::vector<bool>& keep) {
    std::vector<std::pair<std::size_t, std::size_t>> todo{{first, last}};
    while (!todo.empty()) {
        const auto [a, b] = todo.back();
        todo.pop_back();
        if (b <= a + 1) {
            continue;
        }
        const float ax = static_cast<float>(pts[a].x);
        const float ay = static_cast<float>(pts[a].y);
        const float dx = static_cast<float>(pts[b % pts.size()].x) - ax;
        const float dy = static_cast<float>(pts[b % pts.size()].y) - ay;
        const float len = std::sqrt(dx * dx + dy * dy);
        float worst = -1.0f;
        std::size_t at = a;
        for (std::size_t i = a + 1; i < b; ++i) {
            const float px = static_cast<float>(pts[i].x) - ax;
            const float py = static_cast<float>(pts[i].y) - ay;
            const float d =
                len > 0.0f ? std::abs(px * dy - py * dx) / len : std::sqrt(px * px + py * py);
            if (d > worst) {
                worst = d;
                at = i;
            }
        }
        if (worst > eps) {
            keep[at] = true;
            todo.push_back({a, at});
            todo.push_back({at, b});
        }
    }
}

constexpr float kWallPiece = 6.0f;

// The walls: marching squares over the blocks' centres (walkable where the
// nibble is not 0), chained into closed loops and straightened to within
// 0.6 blocks. Points are kept in half blocks while tracing: block i's centre
// is 2i+1, the edge between blocks i and i+1 is 2i+2.
std::vector<Contour> wall_contours(const Blocks& b) {
    struct Seg {
        HalfPoint a;
        HalfPoint b;
    };
    std::vector<Seg> segs;
    for (int y = -1; y < b.rows; ++y) {
        for (int x = -1; x < b.cols; ++x) {
            // Corners counter-clockwise from (x, y); edge i runs from corner
            // i to corner i + 1.
            const bool c[4] = {b.at(x, y) != 0, b.at(x + 1, y) != 0, b.at(x + 1, y + 1) != 0,
                               b.at(x, y + 1) != 0};
            const HalfPoint e[4] = {{2 * x + 2, 2 * y + 1},
                                    {2 * x + 3, 2 * y + 2},
                                    {2 * x + 2, 2 * y + 3},
                                    {2 * x + 1, 2 * y + 2}};
            int crossed[4];
            int n = 0;
            for (int i = 0; i < 4; ++i) {
                if (c[i] != c[(i + 1) % 4]) {
                    crossed[n++] = i;
                }
            }
            if (n == 2) {
                segs.push_back({e[crossed[0]], e[crossed[1]]});
            } else if (n == 4) {
                // Diagonal: the walkable corners stay joined, the others are
                // cut off.
                if (c[0]) {
                    segs.push_back({e[0], e[1]});
                    segs.push_back({e[2], e[3]});
                } else {
                    segs.push_back({e[3], e[0]});
                    segs.push_back({e[1], e[2]});
                }
            }
        }
    }

    // Every point has exactly two segments: the grid is closed by 0 outside.
    const auto key = [](HalfPoint p) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(p.x + 4)) << 32) |
               static_cast<std::uint32_t>(p.y + 4);
    };
    std::unordered_map<std::uint64_t, std::array<int, 2>> at;
    at.reserve(segs.size() * 2);
    for (int i = 0; i < static_cast<int>(segs.size()); ++i) {
        for (const HalfPoint p :
             {segs[static_cast<std::size_t>(i)].a, segs[static_cast<std::size_t>(i)].b}) {
            auto [it, fresh] = at.try_emplace(key(p), std::array<int, 2>{i, -1});
            if (!fresh) {
                it->second[1] = i;
            }
        }
    }

    std::vector<Contour> out;
    std::vector<bool> used(segs.size(), false);
    std::vector<HalfPoint> loop;
    std::vector<bool> keep;
    const float half = static_cast<float>(b.step) * 0.5f;
    for (std::size_t s = 0; s < segs.size(); ++s) {
        if (used[s]) {
            continue;
        }
        used[s] = true;
        loop.assign({segs[s].a, segs[s].b});
        int prev = static_cast<int>(s);
        for (;;) {
            const auto& pair = at[key(loop.back())];
            const int next = pair[0] == prev ? pair[1] : pair[0];
            if (next < 0 || used[static_cast<std::size_t>(next)]) {
                break;
            }
            used[static_cast<std::size_t>(next)] = true;
            const Seg& g = segs[static_cast<std::size_t>(next)];
            const HalfPoint other = g.a == loop.back() ? g.b : g.a;
            if (other == loop.front()) {
                break;
            }
            loop.push_back(other);
            prev = next;
        }
        if (loop.size() < 3) {
            continue;
        }
        // Split the loop at its point farthest from the first, so both halves
        // are open runs.
        std::size_t far = 0;
        int far_d = -1;
        for (std::size_t i = 1; i < loop.size(); ++i) {
            const int dx = loop[i].x - loop[0].x;
            const int dy = loop[i].y - loop[0].y;
            if (dx * dx + dy * dy > far_d) {
                far_d = dx * dx + dy * dy;
                far = i;
            }
        }
        keep.assign(loop.size(), false);
        keep[0] = true;
        keep[far] = true;
        simplify(loop, 0, far, 1.2f, keep);
        simplify(loop, far, loop.size(), 1.2f, keep);
        Contour c{{}, 1e9f, 1e9f, -1e9f, -1e9f};
        for (std::size_t i = 0; i < loop.size(); ++i) {
            if (!keep[i]) {
                continue;
            }
            const ImVec2 p(static_cast<float>(loop[i].x) * half,
                           static_cast<float>(loop[i].y) * half);
            c.pts.push_back(p);
            c.x0 = (std::min)(c.x0, p.x);
            c.y0 = (std::min)(c.y0, p.y);
            c.x1 = (std::max)(c.x1, p.x);
            c.y1 = (std::max)(c.y1, p.y);
        }
        // No segment longer than kWallPiece cells, so that one sample of what
        // is explored stands for each.
        std::vector<ImVec2> pieces;
        for (std::size_t i = 0; i < c.pts.size(); ++i) {
            const ImVec2 a = c.pts[i];
            const ImVec2 q = c.pts[(i + 1) % c.pts.size()];
            const float len = std::hypot(q.x - a.x, q.y - a.y);
            const int n = (std::max)(1, static_cast<int>(std::ceil(len / kWallPiece)));
            for (int k = 0; k < n; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(n);
                pieces.emplace_back(a.x + (q.x - a.x) * t, a.y + (q.y - a.y) * t);
            }
        }
        c.pts = std::move(pieces);
        if (c.pts.size() >= 3) {
            out.push_back(std::move(c));
        }
    }
    return out;
}

// The meshes of one walk grid, built per level as they are first drawn; the
// reader makes a new grid only when it changed.
struct Terrain {
    std::shared_ptr<const WalkGrid> walk;
    std::optional<std::vector<TerrainRect>> fill[kMaxTerrainLevel + 1];
    std::optional<std::vector<Contour>> walls;

    const std::vector<TerrainRect>& fill_at(int level) {
        if (!fill[level]) {
            fill[level] = fill_mesh(blocks(*walk, level));
        }
        return *fill[level];
    }
    const std::vector<Contour>& wall_loops() {
        if (!walls) {
            walls = wall_contours(blocks(*walk, 0));
        }
        return *walls;
    }
};

Terrain& terrain_of(const std::shared_ptr<const WalkGrid>& walk) {
    static Terrain t;
    if (t.walk != walk) {
        t = Terrain{};
        t.walk = walk;
    }
    return t;
}

// The coarsest fill level whose blocks are still more than a pixel wide.
int fill_level(float zoom) {
    int level = 0;
    while (level < kMaxTerrainLevel && static_cast<float>(2 << level) * zoom <= 2.0f) {
        ++level;
    }
    return level;
}

// ---- View ---------------------------------------------------------------------

// Grid to screen: anchor + zoom * m * (grid - centre).
struct Xform {
    ImVec2 anchor;
    float cx = 0.0f;
    float cy = 0.0f;
    float zoom = 1.0f;
    std::array<float, 4> m{1.0f, 0.0f, 0.0f, -1.0f};

    [[nodiscard]] ImVec2 to_screen(float gx, float gy) const {
        const float dx = gx - cx;
        const float dy = gy - cy;
        return {anchor.x + (m[0] * dx + m[1] * dy) * zoom,
                anchor.y + (m[2] * dx + m[3] * dy) * zoom};
    }
    // A screen offset in pixels, as a grid offset.
    void to_grid(float sx, float sy, float& dx, float& dy) const {
        const float det = (m[0] * m[3] - m[1] * m[2]) * zoom;
        dx = (m[3] * sx - m[1] * sy) / det;
        dy = (m[0] * sy - m[2] * sx) / det;
    }
};

// Grid offsets to screen offsets at one pixel per cell: north up, or as the
// camera draws the ground about the player (the projection of ten cells
// along each axis, normalised to unit area).
std::array<float, 4> turn_matrix(Turn turn, const Scene& scene) {
    if (turn == Turn::Perspective) {
        constexpr float kSpan = 10.0f * game::off::kWorldPerGrid;
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        const float wx = scene.player_x * game::off::kWorldPerGrid;
        const float wy = scene.player_y * game::off::kWorldPerGrid;
        ImVec2 o;
        ImVec2 ex;
        ImVec2 ey;
        const auto& cam = scene.camera;
        if (cam.project(wx, wy, scene.player_z, size.x, size.y, &o.x, &o.y) &&
            cam.project(wx + kSpan, wy, scene.player_z, size.x, size.y, &ex.x, &ex.y) &&
            cam.project(wx, wy + kSpan, scene.player_z, size.x, size.y, &ey.x, &ey.y)) {
            std::array<float, 4> m{ex.x - o.x, ey.x - o.x, ex.y - o.y, ey.y - o.y};
            if (const float det = std::abs(m[0] * m[3] - m[1] * m[2]); det > 1e-6f) {
                for (float& v : m) {
                    v /= std::sqrt(det);
                }
                return m;
            }
        }
    }
    return {1.0f, 0.0f, 0.0f, -1.0f};
}

// Pan and zoom of one layout, kept across frames and areas.
struct View {
    float cx = 0.0f;
    float cy = 0.0f;
    float zoom = 0.0f;  // pixels per cell, easing towards the look's
    // While not following: the screen offset from the anchor that the wheel
    // zooms about.
    ImVec2 zoom_at{};
    bool follow = true;
    int seen_w = -1;  // the area's grid, to tell a new area
    int seen_h = -1;
};

View g_views[kLayouts];

// Moves the view one frame on (following, easing the zoom) and returns its
// transform.
Xform step_view(View& view,
                Look& look,
                const WalkGrid& walk,
                ImVec2 size,
                ImVec2 anchor,
                ImVec2 player,
                const std::array<float, 4>& m) {
    if (view.seen_w != walk.width || view.seen_h != walk.height) {
        view.follow = true;  // a new area
        view.seen_w = walk.width;
        view.seen_h = walk.height;
    }
    const float fit = (std::min)(size.x / static_cast<float>(walk.width),
                                 size.y / static_cast<float>(walk.height));
    look.zoom = std::clamp(look.zoom, kZoomMin, (std::max)(kZoomMin, kMaxCellPx / fit));
    const float target = look.zoom * fit;
    const float old = view.zoom > 0.0f ? view.zoom : target;
    const float t = 1.0f - std::exp(-ImGui::GetIO().DeltaTime * 14.0f);
    view.zoom = std::exp(std::log(old) + (std::log(target) - std::log(old)) * t);
    if (std::abs(std::log(target / view.zoom)) < 1e-3f) {
        view.zoom = target;
    }
    Xform x{anchor, view.cx, view.cy, view.zoom, m};
    if (view.follow) {
        x.cx = view.cx = player.x;
        x.cy = view.cy = player.y;
        view.zoom_at = {};
    } else if (view.zoom != old) {
        // Keep the grid under zoom_at where it is.
        float bx = 0.0f;
        float by = 0.0f;
        float ax = 0.0f;
        float ay = 0.0f;
        Xform before = x;
        before.zoom = old;
        before.to_grid(view.zoom_at.x, view.zoom_at.y, bx, by);
        x.to_grid(view.zoom_at.x, view.zoom_at.y, ax, ay);
        x.cx = view.cx += bx - ax;
        x.cy = view.cy += by - ay;
    }
    if (view.zoom == target) {
        view.zoom_at = {};
    }
    return x;
}

// ---- Drawing --------------------------------------------------------------------

// The look's halo colour at `alpha` times its opacity; 0 when it has none.
ImU32 halo_color(const Look& look, float alpha) {
    return with_alpha(look.halo_rgb, look.halo * alpha);
}

// A label left-aligned at `at`, ringed in the halo colour at `alpha`.
void draw_label(ImDrawList* dl,
                const Look& look,
                float alpha,
                ImVec2 at,
                ImU32 color,
                std::string_view text) {
    const char* begin = text.data();
    const char* end = begin + text.size();
    if (look.halo > 0.0f) {
        const ImU32 ring = halo_color(look, alpha);
        const float o = (std::max)(1.0f, std::round(look.halo_width));
        for (const auto [dx, dy] : {std::pair{-o, -o}, {0.0f, -o}, {o, -o}, {-o, 0.0f}, {o, 0.0f},
                                    {-o, o}, {0.0f, o}, {o, o}}) {
            dl->AddText(ImVec2(at.x + dx, at.y + dy), ring, begin, end);
        }
    }
    dl->AddText(at, color, begin, end);
}

// A mark the game no longer holds that moves: greyed and faded by the look's
// last_seen, then out over game::kLastSeenFor. Others as they are.
float last_seen_alpha(const Mark& m, const Look& look) {
    if (m.unseen_s <= 0.0f || !m.moves) {
        return 1.0f;
    }
    return look.last_seen * std::clamp(1.0f - m.unseen_s / game::kLastSeenFor, 0.0f, 1.0f);
}

void draw_marks(ImDrawList* dl, const Scene& scene, const Look& look, const Xform& x) {
    struct Drawn {
        ImVec2 p;
        float r;
        const MarkStyle* style;
        std::string_view label;
        float alpha;  // the look's marks opacity, times last_seen_alpha
        int rgb;
    };
    std::vector<Drawn> drawn;
    drawn.reserve(scene.marks.size());
    for (const Mark& m : scene.marks) {
        std::string_view label;
        const MarkStyle& s = mark_style(m, &label);
        const float seen = last_seen_alpha(m, look);
        if (s.show && seen > 0.0f) {
            drawn.push_back({x.to_screen(m.x, m.y), 3.0f * look.mark_size * s.size, &s, label,
                             look.marks * seen, seen < 1.0f ? mixed(s.rgb, 0x808080, 0.5f) : s.rgb});
        }
    }
    // The last seen under those held, then the bigger over the smaller (a boss
    // over its minions); every halo under every mark.
    std::ranges::stable_sort(drawn, [](const Drawn& a, const Drawn& b) {
        return a.alpha != b.alpha ? a.alpha < b.alpha : a.r < b.r;
    });
    if (look.halo > 0.0f) {
        for (const Drawn& d : drawn) {
            draw_shape(dl, d.style->shape, d.p, d.r, look.halo_width, halo_color(look, d.alpha));
        }
    }
    for (const Drawn& d : drawn) {
        draw_shape(dl, d.style->shape, d.p, d.r, 0.0f, with_alpha(d.rgb, d.alpha));
    }
    const float line = ImGui::GetTextLineHeight();
    for (const Drawn& d : drawn) {
        if (d.style->label && !d.label.empty()) {
            const ImVec2 at(d.p.x + shape_extent(d.style->shape, d.r) + 3.0f, d.p.y - line * 0.5f);
            draw_label(dl, look, d.alpha, at, with_alpha(d.rgb, d.alpha), d.label);
        }
    }
}

// A polyline (closed: back to its first point) in dashes `dash` pixels long,
// of colours a and b in turn, starting from its first point.
void dashed_line(ImDrawList* dl,
                 const ImVec2* pts,
                 int n,
                 bool closed,
                 float dash,
                 ImU32 a,
                 ImU32 b,
                 float width,
                 std::vector<ImVec2>& run) {
    run.assign(1, pts[0]);
    float left = dash;  // of the current dash
    bool first = true;
    for (int i = 0; i < (closed ? n : n - 1); ++i) {
        ImVec2 p = pts[i];
        const ImVec2 q = pts[(i + 1) % n];
        float len = std::sqrt((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y));
        while (len > left) {
            const float t = left / len;
            p = ImVec2(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t);
            len -= left;
            run.push_back(p);
            dl->AddPolyline(run.data(), static_cast<int>(run.size()), first ? a : b,
                            ImDrawFlags_None, width);
            run.assign(1, p);
            first = !first;
            left = dash;
        }
        left -= len;
        run.push_back(q);
    }
    dl->AddPolyline(run.data(), static_cast<int>(run.size()), first ? a : b, ImDrawFlags_None,
                    width);
}

// The map in the clip rectangle: ground, walls, marks, the player.
void draw_body(ImDrawList* dl,
               const Scene& scene,
               const Look& look,
               Terrain& terrain,
               const Xform& x,
               ImVec2 clip_min,
               ImVec2 clip_max,
               ImVec2 player) {
    dl->PushClipRect(clip_min, clip_max, true);
    if (look.backdrop > 0.0f) {
        dl->AddRectFilled(clip_min, clip_max,
                          IM_COL32(12, 12, 14, static_cast<int>(look.backdrop * 255.0f)));
    }
    // The grid rectangle in view, for culling.
    float min_gx = x.cx;
    float max_gx = x.cx;
    float min_gy = x.cy;
    float max_gy = x.cy;
    for (const float sx : {clip_min.x, clip_max.x}) {
        for (const float sy : {clip_min.y, clip_max.y}) {
            float dx = 0.0f;
            float dy = 0.0f;
            x.to_grid(sx - x.anchor.x, sy - x.anchor.y, dx, dy);
            min_gx = (std::min)(min_gx, x.cx + dx);
            max_gx = (std::max)(max_gx, x.cx + dx);
            min_gy = (std::min)(min_gy, x.cy + dy);
            max_gy = (std::max)(max_gy, x.cy + dy);
        }
    }
    const float x_first = std::floor(min_gx) - 1.0f;
    const float x_last = std::ceil(max_gx) + 1.0f;
    const float y_first = std::floor(min_gy) - 1.0f;
    const float y_last = std::ceil(max_gy) + 1.0f;

    // How much of its opacity terrain at (gx, gy) keeps: all where explored.
    const Explored* explored = scene.explored.get();
    const auto seen = [&](float gx, float gy) {
        return explored == nullptr || look.unexplored >= 1.0f
                   ? 1.0f
                   : look.unexplored + (1.0f - look.unexplored) * explored->at(gx, gy);
    };
    if (look.fill > 0.0f) {
        for (const TerrainRect& r : terrain.fill_at(fill_level(x.zoom))) {
            const float x0 = static_cast<float>(r.x);
            const float y0 = static_cast<float>(r.y);
            const float x1 = static_cast<float>(r.x + r.w);
            const float y1 = static_cast<float>(r.y + r.h);
            if (x1 < x_first || x0 > x_last || y1 < y_first || y0 > y_last) {
                continue;
            }
            // Brighter further from walls.
            const float k = static_cast<float>((std::min)(42 + static_cast<int>(r.n) * 8, 160)) / 160.0f;
            const float a = look.fill * seen((x0 + x1) * 0.5f, (y0 + y1) * 0.5f);
            dl->AddQuadFilled(x.to_screen(x0, y1), x.to_screen(x1, y1), x.to_screen(x1, y0),
                              x.to_screen(x0, y0), with_alpha(scaled(look.fill_rgb, k), a));
        }
    }
    if (look.outline > 0.0f) {
        // The loops in view (not too small to see) as runs of segments that
        // keep the same part of their opacity (in steps of kSeenSteps), on
        // screen.
        constexpr float kSeenSteps = 8.0f;
        struct Run {
            std::size_t at;  // into pts
            int n;
            bool closed;  // a whole loop
            float seen;
        };
        std::vector<ImVec2> pts;
        std::vector<Run> runs;
        std::vector<float> step;  // of each segment of a loop
        for (const Contour& c : terrain.wall_loops()) {
            if (c.x1 < x_first || c.x0 > x_last || c.y1 < y_first || c.y0 > y_last ||
                (std::max)(c.x1 - c.x0, c.y1 - c.y0) * x.zoom < 2.0f) {
                continue;
            }
            const int n = static_cast<int>(c.pts.size());
            step.resize(c.pts.size());
            for (int i = 0; i < n; ++i) {
                const ImVec2 a = c.pts[static_cast<std::size_t>(i)];
                const ImVec2 b = c.pts[static_cast<std::size_t>((i + 1) % n)];
                step[static_cast<std::size_t>(i)] =
                    std::round(seen((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f) * kSeenSteps) / kSeenSteps;
            }
            // Start where a run starts, so none wraps past the end.
            int first = 0;
            while (first < n && step[static_cast<std::size_t>(first)] ==
                                    step[static_cast<std::size_t>((first + n - 1) % n)]) {
                ++first;
            }
            if (first == n) {
                runs.push_back({pts.size(), n, true, step[0]});
                for (const ImVec2& p : c.pts) {
                    pts.push_back(x.to_screen(p.x, p.y));
                }
                continue;
            }
            for (int done = 0; done < n;) {
                const int s0 = (first + done) % n;
                const float v = step[static_cast<std::size_t>(s0)];
                int len = 1;
                while (done + len < n && step[static_cast<std::size_t>((s0 + len) % n)] == v) {
                    ++len;
                }
                runs.push_back({pts.size(), len + 1, false, v});
                for (int k = 0; k <= len; ++k) {
                    const ImVec2 p = c.pts[static_cast<std::size_t>((s0 + k) % n)];
                    pts.push_back(x.to_screen(p.x, p.y));
                }
                done += len;
            }
        }
        const ImDrawFlags shut = ImDrawFlags_Closed;
        if (look.halo > 0.0f) {
            for (const Run& r : runs) {
                dl->AddPolyline(&pts[r.at], r.n, halo_color(look, look.outline * r.seen),
                                r.closed ? shut : ImDrawFlags_None,
                                look.outline_width + 2.0f * look.halo_width);
            }
        }
        const float swing = look.pulse * 0.5f *
                            (1.0f - static_cast<float>(std::cos(ImGui::GetTime() * 2.0 * IM_PI / kPulsePeriod)));
        const int rgb = mixed(look.outline_rgb, look.halo_rgb, swing);
        std::vector<ImVec2> dash;
        for (const Run& r : runs) {
            const ImU32 color = with_alpha(rgb, look.outline * r.seen);
            if (look.wall == Wall::Dashed) {
                dashed_line(dl, &pts[r.at], r.n, r.closed, look.dash_px, color,
                            with_alpha(look.halo_rgb, look.outline * r.seen), look.outline_width,
                            dash);
            } else {
                dl->AddPolyline(&pts[r.at], r.n, color, r.closed ? shut : ImDrawFlags_None,
                                look.outline_width);
            }
        }
    }
    draw_marks(dl, scene, look, x);
    const ImVec2 p = x.to_screen(player.x, player.y);
    const float r = 4.0f * look.mark_size;
    if (look.halo > 0.0f) {
        dl->AddCircleFilled(p, r + (std::max)(1.5f, look.halo_width), halo_color(look, look.marks), 16);
    }
    dl->AddCircleFilled(p, r, faded(IM_COL32(255, 255, 255, 240), look.marks), 16);
    dl->PopClipRect();
}

// One window either way, click-through unless Ctrl is held: a window to place
// and size, or the whole screen about the player behind every other window.
void draw_window(const Scene& scene) {
    const bool overlay = g_opts.layout == Layout::Overlay;
    View& view = g_views[static_cast<int>(g_opts.layout)];
    const bool ctrl = ImGui::GetIO().KeyCtrl;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav;
    if (!ctrl) {
        flags |= ImGuiWindowFlags_NoInputs;
    }
    if (overlay) {
        flags |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(display);
    } else {
        ImGui::SetNextWindowSize(ImVec2(320.0f, 320.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2((std::max)(display.x - 340.0f, 20.0f), 20.0f),
                                ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(160.0f, 160.0f),
            ImVec2((std::max)(display.x, 160.0f), (std::max)(display.y, 160.0f)));
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, !overlay && g_opts.border ? 1.0f : 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.62f, 0.70f, 0.62f, 0.6f));
    const bool open = ImGui::Begin(overlay ? kOverlayWindow : kWindow, nullptr, flags);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    if (overlay) {
        // Under every other window, for input as for drawing.
        ImGui::BringWindowToDisplayBack(ImGui::GetCurrentWindow());
    }
    if (!open) {
        ImGui::End();
        return;
    }
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 size((std::max)(avail.x, 32.0f), (std::max)(avail.y, 32.0f));
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::InvisibleButton("##mapview", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();

    if (scene.ok && scene.walk && scene.walk->width > 0 && scene.walk->height > 0) {
        Look& look = g_opts.look();
        const ImVec2 player(scene.player_x, scene.player_y);
        // The overlay puts the map's player where the game draws the player.
        ImVec2 anchor(origin.x + size.x * 0.5f, origin.y + size.y * 0.5f);
        if (overlay) {
            ImVec2 p;
            if (scene.camera.project(scene.player_x * game::off::kWorldPerGrid,
                                     scene.player_y * game::off::kWorldPerGrid, scene.player_z,
                                     display.x, display.y, &p.x, &p.y)) {
                anchor = p;
            }
        }
        const auto m = turn_matrix(look.turn, scene);
        if (hovered && ImGui::GetIO().MouseWheel != 0.0f) {
            // Following zooms about the player; otherwise about the mouse.
            look.zoom *= ImGui::GetIO().MouseWheel < 0.0f ? 1.0f / 1.25f : 1.25f;
            view.zoom_at = ImVec2(ImGui::GetIO().MousePos.x - anchor.x,
                                  ImGui::GetIO().MousePos.y - anchor.y);
            ImGui::MarkIniSettingsDirty();
        }
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            view.follow = true;
        }
        if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            const Xform at{anchor, view.cx, view.cy, view.zoom > 0.0f ? view.zoom : 1.0f, m};
            float dx = 0.0f;
            float dy = 0.0f;
            at.to_grid(ImGui::GetIO().MouseDelta.x, ImGui::GetIO().MouseDelta.y, dx, dy);
            view.cx -= dx;
            view.cy -= dy;
            view.follow = false;
        }
        const Xform x = step_view(view, look, *scene.walk, size, anchor, player, m);
        draw_body(dl, scene, look, terrain_of(scene.walk), x, origin, end, player);
    } else if (!overlay) {
        dl->AddRectFilled(origin, end, IM_COL32(12, 12, 14, 160));
        dl->AddText(ImVec2(origin.x + 8.0f, origin.y + 8.0f), IM_COL32(220, 220, 220, 230),
                    scene.ok ? "reading the area..." : scene.why.c_str());
    }
    if (!overlay && active && ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
        ImVec2 pos = ImGui::GetWindowPos();
        pos.x += ImGui::GetIO().MouseDelta.x;
        pos.y += ImGui::GetIO().MouseDelta.y;
        ImGui::SetWindowPos(pos);
    }
    if (ctrl && hovered) {
        const char* hint = overlay ? "drag pan    wheel zoom    double-click follow"
                                   : "drag pan    right-drag move    wheel zoom    "
                                     "double-click follow";
        const ImVec2 text(origin.x + 8.0f, origin.y + (overlay ? 8.0f : 6.0f));
        const ImVec2 ts = ImGui::CalcTextSize(hint);
        dl->AddRectFilled(ImVec2(text.x - 4.0f, text.y - 1.0f),
                          ImVec2(text.x + ts.x + 4.0f, text.y + ts.y + 1.0f),
                          IM_COL32(8, 8, 10, 170));
        dl->AddText(text, IM_COL32(235, 235, 235, 230), hint);
    }
    ImGui::End();
}

// ---- Settings ------------------------------------------------------------------

void* settings_open(ImGuiContext*, ImGuiSettingsHandler*, const char* name) {
    return std::strcmp(name, "options") == 0 ? &g_opts : nullptr;
}

void settings_line(ImGuiContext*, ImGuiSettingsHandler*, void*, const char* line) {
    int i = 0;
    float f = 0.0f;
    int l = 0;
    if (sscanf_s(line, "show=%d", &i) == 1) {
        g_opts.show = i != 0;
    } else if (sscanf_s(line, "layout=%d", &i) == 1) {
        g_opts.layout = i == 1 ? Layout::Overlay : Layout::Window;
    } else if (sscanf_s(line, "zoom%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].zoom = std::clamp(f, kZoomMin, kZoomMax);
    } else if (sscanf_s(line, "backdrop%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].backdrop = std::clamp(f, 0.0f, 1.0f);
    } else if (sscanf_s(line, "fill%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].fill = std::clamp(f, 0.0f, 1.0f);
    } else if (sscanf_s(line, "outline%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].outline = std::clamp(f, 0.0f, 1.0f);
    } else if (sscanf_s(line, "marks%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].marks = std::clamp(f, 0.0f, 1.0f);
    } else if (sscanf_s(line, "turn%d=%d", &l, &i) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].turn = i == 0 ? Turn::North : Turn::Perspective;
    } else if (sscanf_s(line, "fill_rgb%d=%d", &l, &i) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].fill_rgb = i & 0xFFFFFF;
    } else if (sscanf_s(line, "outline_rgb%d=%d", &l, &i) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].outline_rgb = i & 0xFFFFFF;
    } else if (sscanf_s(line, "outline_width%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].outline_width = std::clamp(f, 1.0f, 4.0f);
    } else if (sscanf_s(line, "mark_size%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].mark_size = std::clamp(f, 0.5f, 3.0f);
    } else if (sscanf_s(line, "halo%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].halo = std::clamp(f, 0.0f, 1.0f);
    } else if (sscanf_s(line, "halo_width%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].halo_width = std::clamp(f, 0.5f, 4.0f);
    } else if (sscanf_s(line, "halo_rgb%d=%d", &l, &i) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].halo_rgb = i & 0xFFFFFF;
    } else if (sscanf_s(line, "wall%d=%d", &l, &i) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].wall = i == 1 ? Wall::Dashed : Wall::Solid;
    } else if (sscanf_s(line, "dash%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].dash_px = std::clamp(f, 3.0f, 40.0f);
    } else if (sscanf_s(line, "pulse%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].pulse = std::clamp(f, 0.0f, 1.0f);
    } else if (sscanf_s(line, "unexplored%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].unexplored = std::clamp(f, 0.0f, 1.0f);
    } else if (sscanf_s(line, "last_seen%d=%f", &l, &f) == 2 && l >= 0 && l < kLayouts) {
        g_opts.looks[l].last_seen = std::clamp(f, 0.0f, 1.0f);
    } else if (sscanf_s(line, "border=%d", &i) == 1) {
        g_opts.border = i != 0;
    }
}

void settings_write(ImGuiContext*, ImGuiSettingsHandler* handler, ImGuiTextBuffer* buf) {
    const Options& o = g_opts;
    buf->appendf("[%s][options]\n", handler->TypeName);
    buf->appendf("show=%d\nlayout=%d\n", o.show ? 1 : 0, static_cast<int>(o.layout));
    for (int l = 0; l < kLayouts; ++l) {
        const Look& k = o.looks[l];
        buf->appendf("zoom%d=%.3f\nbackdrop%d=%.2f\nfill%d=%.2f\noutline%d=%.2f\nmarks%d=%.2f\n"
                     "turn%d=%d\n",
                     l, k.zoom, l, k.backdrop, l, k.fill, l, k.outline, l, k.marks, l,
                     static_cast<int>(k.turn));
        buf->appendf("fill_rgb%d=%d\noutline_rgb%d=%d\noutline_width%d=%.1f\nmark_size%d=%.1f\n", l,
                     k.fill_rgb, l, k.outline_rgb, l, k.outline_width, l, k.mark_size);
        buf->appendf("halo%d=%.2f\nhalo_width%d=%.1f\nhalo_rgb%d=%d\nwall%d=%d\ndash%d=%.0f\n"
                     "pulse%d=%.2f\n",
                     l, k.halo, l, k.halo_width, l, k.halo_rgb, l, static_cast<int>(k.wall), l,
                     k.dash_px, l, k.pulse);
        buf->appendf("unexplored%d=%.2f\nlast_seen%d=%.2f\n", l, k.unexplored, l, k.last_seen);
    }
    buf->appendf("border=%d\n\n", o.border ? 1 : 0);
}

// The current layout's look and contrast; true when it changed.
bool look_options(bool window, std::span<const int> in_use) {
    bool dirty = false;
    ImGui::PushItemWidth(ImGui::GetFontSize() * 12.0f);
    Look& look = g_opts.look();
    ImGui::SeparatorText(window ? "As the window" : "As the overlay");
    int turn = static_cast<int>(look.turn);
    if (ImGui::Combo("up", &turn, "north\0as the game draws it\0")) {
        look.turn = static_cast<Turn>(turn);
        dirty = true;
    }
    tooltip("north: the grid fixed. as the game draws it: the camera's view of the ground "
            "about the player, so the overlay lines up with the game.");
    dirty |= ImGui::SliderFloat("zoom", &look.zoom, kZoomMin, kZoomMax, "%.2fx the whole area",
                                ImGuiSliderFlags_Logarithmic);
    dirty |= percent_slider("backdrop", &look.backdrop);
    tooltip("A dark wash behind the map.");
    dirty |= percent_slider("ground", &look.fill);
    tooltip("Walkable ground, brighter further from walls. 0 leaves it out.");
    ImGui::SameLine();
    dirty |= color_edit("ground colour", &look.fill_rgb, in_use);
    dirty |= percent_slider("walls", &look.outline);
    ImGui::SameLine();
    dirty |= color_edit("wall colour", &look.outline_rgb, in_use);
    dirty |= ImGui::SliderFloat("wall width", &look.outline_width, 1.0f, 4.0f, "%.1f px");
    dirty |= percent_slider("marks", &look.marks);
    tooltip("Monsters, POIs, other players and you.");
    dirty |= ImGui::SliderFloat("mark size", &look.mark_size, 0.5f, 3.0f, "%.1fx");
    tooltip("Each kind's own size (the marks view) times this.");

    ImGui::SeparatorText("Memory");
    dirty |= percent_slider("unexplored", &look.unexplored);
    tooltip("Walls and ground the minimap has not revealed yet, as a part of their opacity: "
            "100% draws them as the explored.");
    dirty |= percent_slider("last seen", &look.last_seen);
    tooltip("A monster or player the game no longer holds (it is too far), drawn greyed where it "
            "was last seen at this part of its opacity, fading out over a minute. Exits and "
            "POIs stay as they are until you come back near and find them gone.");

    ImGui::SeparatorText("Contrast");
    dirty |= percent_slider("halo", &look.halo);
    tooltip("A casing under walls, marks, labels and you, so they stand out of whatever the "
            "game draws beneath. 0 leaves it out.");
    ImGui::SameLine();
    dirty |= color_edit("halo colour", &look.halo_rgb, in_use);
    dirty |= ImGui::SliderFloat("halo width", &look.halo_width, 0.5f, 4.0f, "%.1f px");
    int wall = static_cast<int>(look.wall);
    if (ImGui::Combo("walls as", &wall, "solid lines\0two-tone dashes\0")) {
        look.wall = static_cast<Wall>(wall);
        dirty = true;
    }
    tooltip("two-tone dashes: the wall colour and the halo colour in turn, one of which shows "
            "on any ground.");
    if (look.wall == Wall::Dashed) {
        dirty |= ImGui::SliderFloat("dash", &look.dash_px, 3.0f, 40.0f, "%.0f px");
    }
    dirty |= percent_slider("pulse", &look.pulse);
    tooltip("The walls swing towards the halo colour and back, every 1.6 s.");
    ImGui::PopItemWidth();
    if (window) {
        dirty |= ImGui::Checkbox("window frame", &g_opts.border);
    }
    return dirty;
}

}  // namespace

void map_install_settings() {
    marks_install_settings();
    ImGuiSettingsHandler h;
    h.TypeName = "PoE2Map";
    h.TypeHash = ImHashStr("PoE2Map");
    h.ReadOpenFn = settings_open;
    h.ReadLineFn = settings_line;
    h.WriteAllFn = settings_write;
    ImGui::AddSettingsHandler(&h);
}

bool map_shown() {
    return g_opts.show;
}

void map_toggle() {
    g_opts.show = !g_opts.show;
    ImGui::MarkIniSettingsDirty();
}

void map_switch_layout() {
    g_opts.layout = g_opts.layout == Layout::Window ? Layout::Overlay : Layout::Window;
    ImGui::MarkIniSettingsDirty();
}

void map_options(const Scene& scene) {
    bool dirty = false;
    dirty |= ImGui::Checkbox("show (F11)", &g_opts.show);
    ImGui::SameLine();
    int layout = static_cast<int>(g_opts.layout);
    dirty |= ImGui::RadioButton("window", &layout, static_cast<int>(Layout::Window));
    tooltip("A window to place: hold Ctrl over it to pan, zoom and move it.");
    ImGui::SameLine();
    dirty |= ImGui::RadioButton("overlay", &layout, static_cast<int>(Layout::Overlay));
    tooltip("The whole screen about the player, under the other windows and click-through "
            "unless Ctrl is held. Shift+F11 switches.");
    g_opts.layout = static_cast<Layout>(layout);
    const bool window = g_opts.layout == Layout::Window;

    View& nav = g_views[layout];
    if (ImGui::Button("fit the area") && scene.walk) {
        nav.follow = false;
        nav.zoom_at = {};
        g_opts.look().zoom = 1.0f;
        nav.cx = static_cast<float>(scene.walk->width) * 0.5f;
        nav.cy = static_cast<float>(scene.walk->height) * 0.5f;
        dirty = true;
    }
    ImGui::SameLine();
    ImGui::Checkbox("follow the player", &nav.follow);
    tooltip("Panning stops following; Ctrl+double-click on the map follows again.");

    // Every colour set, each once, for the pickers to offer.
    std::vector<int> set;
    for (const Look& k : g_opts.looks) {
        set.insert(set.end(), {k.fill_rgb, k.outline_rgb, k.halo_rgb});
    }
    marks_colors(&set);
    std::vector<int> in_use;
    for (const int rgb : set) {
        if (std::ranges::find(in_use, rgb) == in_use.end()) {
            in_use.push_back(rgb);
        }
    }

    if (ImGui::BeginTabBar("map views")) {
        if (ImGui::BeginTabItem("look")) {
            dirty |= look_options(window, in_use);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("marks")) {
            marks_options(scene, in_use);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    if (dirty) {
        ImGui::MarkIniSettingsDirty();
    }
    if (scene.walk) {
        ImGui::Spacing();
        const auto remembered = std::ranges::count_if(
            scene.marks, [](const Mark& m) { return m.unseen_s > 0.0f; });
        ImGui::TextDisabled("%dx%d cells · %zu marks, %d remembered%s", scene.walk->width,
                            scene.walk->height, scene.marks.size(), static_cast<int>(remembered),
                            scene.explored ? "" : " · explored unreadable");
    }
}

void draw_map(const Scene& scene) {
    if (!g_opts.show) {
        return;
    }
    // Out of the way of what covers the view (and of its clicks).
    if (scene.ok && !scene.cover.empty()) {
        return;
    }
    draw_window(scene);
}

}  // namespace poe2::ui
