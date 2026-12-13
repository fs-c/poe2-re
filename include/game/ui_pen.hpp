#pragma once

// Drawing with the game's own UI renderer (docs/game/rendering.md): what the
// game's 2D drawing goes through, and a pen that records shapes into the UI
// pass's command list, in a scope of its own.

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace poe2::game {

// The game's functions and globals the pen uses, found by pattern once; null
// with `why` when one is not.
struct UiSites {
    std::uintptr_t draw2d_get = 0;      // maybe_UI::Draw2D::get
    std::uintptr_t alloc_vertices = 0;  // maybe_UI::Draw2D::alloc_vertices
    std::uintptr_t brush_update = 0;
    std::uintptr_t brush = 0;  // g_ui_brush
    std::uintptr_t arena_alloc = 0;
};
[[nodiscard]] const UiSites* ui_sites(std::string* why);

// The Draw2D impl, and the command list current in it (0 outside the
// UIRender task).
[[nodiscard]] std::uintptr_t draw2d_impl(const UiSites& s);
[[nodiscard]] std::uintptr_t current_list(std::uintptr_t impl);

// A UI vertex (maybe_UI::make_vertex); untextured: param 1, the rest 0.
struct UiVertex {
    float x = 0.0f;
    float y = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
    std::uint32_t colour = 0;  // as the brush makes it (+0x14)
    float param = 0.0f;        // the brush's +0x18
    float p18 = 0.0f;
    float p1c = 0.0f;
    float p20 = 0.0f;
    std::uint32_t p24 = 0;
};

struct Pt {
    float x = 0.0f;
    float y = 0.0f;
};

// A circle of radius r about (0, 0), in as many points as its size needs.
[[nodiscard]] std::vector<Pt> circle_points(float r);

// An ARGB colour with its alpha times k (0..1).
[[nodiscard]] std::uint32_t with_opacity(std::uint32_t argb, float k);

// Records into the current list, in a scope of its own (rendering.md "The
// scope") at scale 1: positions are the target's pixels. Only on the
// UIRender task, after the game's UI or within a control's draw (the game's
// scope is as it was after close()); open() fails (nothing recorded) when no
// list is current. Colours are ARGB, through the brush as the game's are.
class UiPen {
   public:
    [[nodiscard]] bool open(const UiSites& s);
    void close();
    // A convex polygon (its points about `at`, in order either way) filled
    // with `fill`, then an edge `rim` px wide of `edge` round it, both
    // antialiased over a pixel.
    void shape(Pt at, std::span<const Pt> points, std::uint32_t fill, float rim,
               std::uint32_t edge);

   private:
    std::uint32_t vertex_colour(std::uint32_t argb);

    const UiSites* s_ = nullptr;
    std::uintptr_t draw2d_ = 0;
    std::uintptr_t list_ = 0;
    std::uintptr_t context_ = 0;
    std::uintptr_t end_ = 0;
    std::uint32_t saved_colour_ = 0;
    std::uint32_t saved_vertex_colour_ = 0;
    std::uint64_t saved_context_[2] = {};
    float param_ = 0.0f;
    // Colours made this scope (the brush's other colours do not change in it).
    struct Made {
        std::uint32_t argb;
        std::uint32_t vertex;
    };
    Made made_[32] = {};
    int n_made_ = 0;
};

}  // namespace poe2::game
