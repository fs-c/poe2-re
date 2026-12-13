#include "game/world_view.hpp"

#include "base/event_log.hpp"
#include "game/access.hpp"
#include "game/danger.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"

#include <array>
#include <string>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

// The camera as camera_world_to_screen projects (docs/game/world.md
// "Camera"), less the UI viewport's top-left as entity_world_to_ui_pixels
// takes it: the UI target's pixels.
class CameraSurface final : public Surface {
   public:
    CameraSurface(const Terrain& terrain, const std::array<float, 16>& m, float cw, float ch,
                  float left, float top, float vw, float vh)
        : Surface(terrain, vw, vh), m_(m), cw_(cw), ch_(ch), left_(left), top_(top) {}

    // World z is negative up (Positioned::get_world_z): -h.
    [[nodiscard]] std::optional<Pt> project(float wx, float wy, float h) const override {
        const float v[4] = {wx, wy, -h, 1.0f};
        float c[4] = {};
        for (int j = 0; j < 4; ++j) {
            for (int i = 0; i < 4; ++i) {
                c[j] += v[i] * m_[static_cast<std::size_t>(i * 4 + j)];
            }
        }
        if (!(c[3] > 1e-3f)) {
            return std::nullopt;
        }
        return Pt{(c[0] / c[3] + 1.0f) * cw_ / 2.0f - left_,
                  (1.0f - c[1] / c[3]) * ch_ / 2.0f - top_};
    }

   private:
    std::array<float, 16> m_;
    float cw_;
    float ch_;
    float left_;
    float top_;
};

}  // namespace

bool WorldView::find_sites() {
    if (sites_ != nullptr && ui_ != nullptr) {
        return true;
    }
    std::string why;
    sites_ = map_sites(&why);
    ui_ = ui_sites(&why);
    if (sites_ == nullptr || ui_ == nullptr) {
        if (!logged_sites_) {
            logged_sites_ = true;
            auto e = events().event("world_view");
            e.add("ok", false).add("why", why);
            events().write(std::move(e));
        }
        return false;
    }
    return true;
}

void WorldView::before_ui(uintptr_t in_game_state) {
    const DangerOptions& options = danger_options();
    if (!options.in_world.load() || !find_sites()) {
        return;
    }
    // The state the overlay reads the scene of, in an area.
    const Roots r = read_roots();
    if (r.in_game != in_game_state || r.world == 0) {
        return;
    }
    const auto threats = danger();
    if (threats->grounds.empty() && threats->attacks.empty() && threats->projectiles.empty() &&
        (threats->reaches.empty() || !options.reach.load())) {
        return;
    }
    const uintptr_t controller = read_ptr(in_game_state + o::kInGameCameraController);
    std::array<float, 16> m{};
    std::array<std::int32_t, 4> vp{};
    const auto cw = read<std::int32_t>(controller + o::kControllerCamera + o::kCameraWidth);
    const auto ch = read<std::int32_t>(controller + o::kControllerCamera + o::kCameraHeight);
    if (controller == 0 || !cw || !ch || *cw <= 0 || *ch <= 0 ||
        !read_bytes(controller + o::kControllerCamera + o::kCameraWorldToClip, m.data(),
                    sizeof(m)) ||
        !read_bytes(sites_->viewport_rect, vp.data(), sizeof(vp)) || vp[2] <= vp[0] ||
        vp[3] <= vp[1]) {
        return;
    }
    if (!logged_view_) {
        logged_view_ = true;
        auto e = events().event("world_view");
        e.add("ok", true).add("camera_w", *cw).add("camera_h", *ch);
        e.add("viewport", std::to_string(vp[0]) + "," + std::to_string(vp[1]) + "," +
                              std::to_string(vp[2]) + "," + std::to_string(vp[3]));
        events().write(std::move(e));
    }
    const Terrain terrain{sites_->height_at_world, r.world + o::kWorldTileMap};
    const CameraSurface surface(terrain, m, static_cast<float>(*cw), static_cast<float>(*ch),
                                static_cast<float>(vp[0]), static_cast<float>(vp[1]),
                                static_cast<float>(vp[2] - vp[0]),
                                static_cast<float>(vp[3] - vp[1]));
    UiPen pen;
    if (!pen.open(*ui_)) {
        return;
    }
    draw_danger_under(pen, surface, *threats, options);
    draw_danger_over(pen, surface, *threats, options);
    pen.close();
}

}  // namespace poe2::game
