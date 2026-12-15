#pragma once

// What is dangerous near the player (docs/game/monsters.md), drawn the same
// way wherever it is shown: on the game's large map (game/game_map.hpp) and
// in the world itself (game/world_view.hpp). Each shape is laid on the
// ground in world units, every point at the terrain's height there (a
// monster's reach: flat, at the terrain's height under the monster), then
// projected by the Surface it is drawn on:
//
// - hostile ground effects: a circle or a ring of their kind's colour,
//   fading out over their last second;
// - hostile monsters' reach (off by default): a faint ring of their
//   variety's maximum attack distance plus their size, flat at their height
//   (laid on the terrain, a ring that wide would jump at every ledge);
// - hostile monsters' attacks under way: a melee swing's first damage
//   pattern (cone, rectangle, circle or sector) from where and the way its
//   swing was set as it started, and a delayed geometry hit's shape (circle, cone, rectangle) where
//   it lands, each filling outwards until the hit, whole and red while it
//   hits; any other attack a line to its aim and a marker there filling up
//   until the hit; amber as it starts, red as it lands;
// - hostile projectiles in flight: where each will be over the next second
//   if it flies on as it moves now (a corridor its width, fading out ahead).
//
// The scene's danger is handed over from the Present thread to the render
// tasks that draw it.

#include "game/scene.hpp"
#include "game/ui_pen.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace poe2::game {

// What is shown, and where (the panel's "danger" tab sets them, saved in
// the ini).
struct DangerOptions {
    std::atomic<bool> attacks{true};
    std::atomic<bool> grounds{true};
    std::atomic<bool> reach{false};
    std::atomic<bool> projectiles{true};
    std::atomic<bool> on_map{true};    // on the large map
    std::atomic<bool> in_world{true};  // in the world, under the game's UI
};
[[nodiscard]] DangerOptions& danger_options();

// A hostile monster held now: where it is and how far it reaches (world
// units).
struct Reach {
    float x = 0.0f;
    float y = 0.0f;
    float radius = 0.0f;
};

struct Danger {
    std::vector<GroundEffect> grounds;
    std::vector<Attack> attacks;
    std::vector<Reach> reaches;
    std::vector<Projectile> projectiles;
};

// From the Present thread, once a frame: the danger to show from now on.
void publish_danger(const Scene& scene);
// The latest published (empty before the first, or out of an area).
[[nodiscard]] std::shared_ptr<const Danger> danger();

// Terrain::TileMap::get_height_at_world: the height (positive up) of the
// world's terrain at a world point.
struct Terrain {
    std::uintptr_t height_at_world = 0;
    std::uintptr_t tile_map = 0;  // the world's
    [[nodiscard]] float height(float wx, float wy) const;
};

// Where the ground shows on a view, in the UI target's pixels.
class Surface {
   public:
    // `w`, `h`: the view's size in pixels (what is drawn is near it).
    Surface(const Terrain& terrain, float w, float h) : terrain_(terrain), w_(w), h_(h) {}
    virtual ~Surface() = default;

    // A world point at height `h` (positive up); none when it does not show
    // (behind the camera).
    [[nodiscard]] virtual std::optional<Pt> project(float wx, float wy, float h) const = 0;
    // The terrain's height at a world point.
    [[nodiscard]] float ground_height(float wx, float wy) const { return terrain_.height(wx, wy); }
    // A world point on the ground, at the terrain's height there.
    [[nodiscard]] std::optional<Pt> ground(float wx, float wy) const {
        return project(wx, wy, ground_height(wx, wy));
    }
    // Within `margin` pixels of the view.
    [[nodiscard]] bool near_view(Pt p, float margin) const {
        return p.x > -margin && p.y > -margin && p.x < w_ + margin && p.y < h_ + margin;
    }
    // Sizes in pixels are at this view height: 1 at 1440.
    [[nodiscard]] float scale() const { return h_ / 1440.0f; }
    [[nodiscard]] float height() const { return h_; }

   private:
    Terrain terrain_;
    float w_;
    float h_;
};

// Under what else the view shows (the map's marks): ground effects, reach.
void draw_danger_under(UiPen& pen, const Surface& surface, const Danger& danger,
                       const DangerOptions& options);
// Over it: attacks under way, projectiles.
void draw_danger_over(UiPen& pen, const Surface& surface, const Danger& danger,
                      const DangerOptions& options);

}  // namespace poe2::game
