#include "game/ui_pen.hpp"

#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"
#include "game/pattern.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

static_assert(sizeof(UiVertex) == o::kUiVertexSize);

using GetFn = uintptr_t (*)();
using AllocVerticesFn = UiVertex* (*)(uintptr_t draw2d, int n);
using BrushUpdateFn = void (*)(void* brush);
using ArenaAllocFn = std::uint8_t* (*)(uintptr_t list, std::uint64_t bytes);
using ContextBeginFn = void (*)(uintptr_t context, void* draw_state, std::uint64_t scale);
using ContextEndFn = void (*)(uintptr_t context);

constexpr std::size_t kMaxPoints = 32;
// The most a miter reaches out at a sharp corner, in offsets.
constexpr float kMaxMiter = 4.0f;

}  // namespace

std::vector<Pt> circle_points(float r) {
    const int n = std::clamp(static_cast<int>(r * 2.5f), 10, 24);
    std::vector<Pt> p(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
        p[static_cast<std::size_t>(i)] = {r * std::cos(a), r * std::sin(a)};
    }
    return p;
}

std::uint32_t with_opacity(std::uint32_t argb, float k) {
    const auto a =
        static_cast<std::uint32_t>(static_cast<float>(argb >> 24) * std::clamp(k, 0.0f, 1.0f));
    return (a << 24) | (argb & 0x00FFFFFFu);
}

const UiSites* ui_sites(std::string* why) {
    static std::optional<UiSites> found;
    if (found) {
        return &*found;
    }
    UiSites s;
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
    bool ok = fn(o::kDraw2DGetAob, &s.draw2d_get, "Draw2D::get");
    ok = fn(o::kDraw2DAllocVerticesAob, &s.alloc_vertices, "Draw2D::alloc_vertices") && ok;
    ok = fn(o::kBrushUpdateAob, &s.brush_update, "brush_update") && ok;
    ok = fn(o::kCommandArenaAllocAob, &s.arena_alloc, "command_arena_alloc") && ok;
    uintptr_t site = 0;
    if (fn(o::kUiBrushAob, &site, "g_ui_brush")) {
        const auto t = rip_target(site, o::kGlobalDisp, o::kGlobalInsnLen);
        if (!t) {
            *why += "g_ui_brush: its site is unreadable; ";
            ok = false;
        } else {
            s.brush = *t;
        }
    } else {
        ok = false;
    }
    if (!ok) {
        return nullptr;
    }
    found = s;
    return &*found;
}

uintptr_t draw2d_impl(const UiSites& s) {
    const uintptr_t d = reinterpret_cast<GetFn>(s.draw2d_get)();
    return read_ptr(d + o::kDraw2DImpl);
}

uintptr_t current_list(uintptr_t impl) {
    const auto index = read<std::int32_t>(impl + o::kDraw2DListIndex);
    if (!index || (*index != 0 && *index != 1)) {
        return 0;
    }
    return read_ptr(impl + o::kDraw2DLists + static_cast<uintptr_t>(*index) * 8);
}

bool UiPen::open(const UiSites& s) {
    const uintptr_t draw2d = reinterpret_cast<GetFn>(s.draw2d_get)();
    const uintptr_t list = current_list(read_ptr(draw2d + o::kDraw2DImpl));
    const uintptr_t context = read_ptr(s.brush + o::kBrushDrawContext);
    const uintptr_t context_vt = read_ptr(context);
    const uintptr_t begin = read_ptr(context_vt + o::kDrawContextBegin * 8);
    const uintptr_t end = read_ptr(context_vt + o::kDrawContextEnd * 8);
    if (list == 0 || rva(begin) == 0 || rva(end) == 0) {
        return false;
    }
    s_ = &s;
    draw2d_ = draw2d;
    list_ = list;
    context_ = context;
    end_ = end;
    n_made_ = 0;
    const auto alloc = reinterpret_cast<ArenaAllocFn>(s.arena_alloc);
    // The scope, as ControlManager's render opens it: at scale 1, so that
    // positions are the target's pixels, in the default target rect.
    *reinterpret_cast<std::uint32_t*>(alloc(list, 4)) = o::kCommandScopeBegin;
    const float one[2] = {1.0f, 1.0f};
    std::uint64_t scale = 0;
    std::memcpy(&scale, one, sizeof(scale));
    std::memcpy(saved_context_, reinterpret_cast<const void*>(context + o::kDrawContextKept),
                sizeof(saved_context_));
    reinterpret_cast<ContextBeginFn>(begin)(context, reinterpret_cast<void*>(s.brush), scale);
    std::uint8_t* target = alloc(list, o::kCommandTargetSize);
    std::memset(target, 0, o::kCommandTargetSize);
    *reinterpret_cast<std::uint32_t*>(target) = o::kCommandTarget;
    const auto* brush = reinterpret_cast<const std::uint8_t*>(s.brush);
    std::memcpy(&saved_colour_, brush + o::kBrushColour, 4);
    std::memcpy(&saved_vertex_colour_, brush + o::kBrushVertexColour, 4);
    std::memcpy(&param_, brush + o::kBrushVertexParam, 4);
    return true;
}

void UiPen::close() {
    if (s_ == nullptr) {
        return;
    }
    auto* brush = reinterpret_cast<std::uint8_t*>(s_->brush);
    std::memcpy(brush + o::kBrushColour, &saved_colour_, 4);
    std::memcpy(brush + o::kBrushVertexColour, &saved_vertex_colour_, 4);
    reinterpret_cast<ContextEndFn>(end_)(context_);
    std::memcpy(reinterpret_cast<void*>(context_ + o::kDrawContextKept), saved_context_,
                sizeof(saved_context_));
    *reinterpret_cast<std::uint32_t*>(reinterpret_cast<ArenaAllocFn>(s_->arena_alloc)(list_, 4)) =
        o::kCommandScopeEnd;
    s_ = nullptr;
}

std::uint32_t UiPen::vertex_colour(std::uint32_t argb) {
    for (int i = 0; i < n_made_; ++i) {
        if (made_[i].argb == argb) {
            return made_[i].vertex;
        }
    }
    auto* brush = reinterpret_cast<std::uint8_t*>(s_->brush);
    std::memcpy(brush + o::kBrushColour, &argb, 4);
    reinterpret_cast<BrushUpdateFn>(s_->brush_update)(brush);
    std::uint32_t vertex = 0;
    std::memcpy(&vertex, brush + o::kBrushVertexColour, 4);
    if (n_made_ < static_cast<int>(std::size(made_))) {
        made_[n_made_++] = {argb, vertex};
    }
    return vertex;
}

void UiPen::shape(Pt at, std::span<const Pt> points, std::uint32_t fill, float rim,
                  std::uint32_t edge) {
    const std::size_t n = points.size();
    if (s_ == nullptr || n < 3 || n > kMaxPoints) {
        return;
    }
    // Outward edge normals (by the winding), then each point's miter: the
    // way its outline moves out by one.
    float area = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const Pt& a = points[i];
        const Pt& b = points[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    const float out = area >= 0.0f ? 1.0f : -1.0f;
    std::array<Pt, kMaxPoints> normal{};
    for (std::size_t i = 0; i < n; ++i) {
        const Pt& a = points[i];
        const Pt& b = points[(i + 1) % n];
        const float ex = b.x - a.x;
        const float ey = b.y - a.y;
        const float len = std::max(std::hypot(ex, ey), 1e-6f);
        normal[i] = {out * ey / len, -out * ex / len};
    }
    std::array<Pt, kMaxPoints> miter{};
    for (std::size_t i = 0; i < n; ++i) {
        const Pt& n0 = normal[(i + n - 1) % n];
        const Pt& n1 = normal[i];
        float mx = n0.x + n1.x;
        float my = n0.y + n1.y;
        const float len = std::max(std::hypot(mx, my), 1e-6f);
        mx /= len;
        my /= len;
        const float k = std::min(1.0f / std::max(mx * n1.x + my * n1.y, 1e-3f), kMaxMiter);
        miter[i] = {mx * k, my * k};
    }

    // Outlines from the inside out, each at an offset with a colour: the
    // fill fades into the edge across the outline, the edge out across rim.
    struct Ring {
        float d;
        std::uint32_t colour;
    };
    std::array<Ring, 4> rings{};
    std::size_t n_rings = 0;
    rings[n_rings++] = {-0.5f, vertex_colour(fill)};
    if (rim > 0.0f) {
        rings[n_rings++] = {0.5f, vertex_colour(edge)};
        if (rim > 1.0f) {
            rings[n_rings++] = {rim - 0.5f, vertex_colour(edge)};
        }
        rings[n_rings++] = {rim + 0.5f, vertex_colour(edge & 0x00FFFFFFu)};
    } else {
        rings[n_rings++] = {0.5f, vertex_colour(fill & 0x00FFFFFFu)};
    }

    const int count = static_cast<int>((n - 2) * 3 + (n_rings - 1) * n * 6);
    UiVertex* v = reinterpret_cast<AllocVerticesFn>(s_->alloc_vertices)(draw2d_, count);
    if (v == nullptr) {
        return;
    }
    UiVertex base{};
    base.param = param_;
    const auto put = [&](std::size_t ring, std::size_t i) {
        UiVertex x = base;
        x.x = at.x + points[i % n].x + miter[i % n].x * rings[ring].d;
        x.y = at.y + points[i % n].y + miter[i % n].y * rings[ring].d;
        x.colour = rings[ring].colour;
        *v++ = x;
    };
    for (std::size_t i = 1; i + 1 < n; ++i) {
        put(0, 0);
        put(0, i);
        put(0, i + 1);
    }
    for (std::size_t r = 0; r + 1 < n_rings; ++r) {
        for (std::size_t i = 0; i < n; ++i) {
            put(r, i);
            put(r + 1, i);
            put(r, i + 1);
            put(r, i + 1);
            put(r + 1, i);
            put(r + 1, i + 1);
        }
    }
    auto* cmd = reinterpret_cast<std::uint32_t*>(
        reinterpret_cast<ArenaAllocFn>(s_->arena_alloc)(list_, 8));
    cmd[0] = o::kCommandDraw;
    cmd[1] = static_cast<std::uint32_t>(count);
}

}  // namespace poe2::game
