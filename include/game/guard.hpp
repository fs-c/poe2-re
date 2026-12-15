#pragma once

// What the overlay does for the player's life (docs/game/character.md
// "Flasks", docs/game/ui.md "Escape menu"):
//
// - a life (mana) flask is used when life (mana) falls to its threshold,
//   and again at most every `flask_every_s` while it stays there;
// - the game is paused (its Esc menu, as Esc opens it) once when life and
//   energy shield together fall to the pause threshold, and not again until
//   they have been above it.
//
// Nothing while the world stands still (paused) or the player is dead.
// Decided on the Present thread from the scene; done on the game's window
// thread, where the game handles its own input, with the functions its
// flask keys and Esc call: "use a life flask" finds the first flask of
// that class with charges and uses it, as the game's own action does.

#include "game/scene.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace poe2::game {

// Off until turned on (the panel's "guard" tab, saved in the ini).
// Thresholds are fractions of the unreserved pool.
struct GuardOptions {
    std::atomic<bool> life_flask{false};
    std::atomic<float> life_flask_at{0.5f};
    std::atomic<bool> mana_flask{false};
    std::atomic<float> mana_flask_at{0.3f};
    std::atomic<float> flask_every_s{3.0f};
    std::atomic<bool> pause{false};
    std::atomic<float> pause_at{0.3f};  // of life + energy shield
};
[[nodiscard]] GuardOptions& guard_options();

enum class Act : std::uint8_t { LifeFlask, ManaFlask, Pause };
[[nodiscard]] const char* act_name(Act act);

// A request for the window thread: the act, and the fraction of the pool
// that called for it.
struct ActRequest {
    Act act = Act::LifeFlask;
    float at = 0.0f;
};

class Guard {
   public:
    // Once a frame, on the Present thread: what to do now.
    [[nodiscard]] std::vector<ActRequest> update(const Scene& scene);

   private:
    double life_flask_at_ = -1e9;  // scene_clock() of the last request
    double mana_flask_at_ = -1e9;
    bool pause_armed_ = true;  // health has been above the pause threshold
};

// Where the game's functions are, found once (offsets.hpp); "" when every
// one is, else why not.
[[nodiscard]] const std::string& guard_unavailable();

// On the game's window thread: does `request` with the game's functions
// and logs a "guard" event of what came of it. Calls into the game: run
// under a fault guard.
void perform(const ActRequest& request);

// What the last act came to, for the panel.
[[nodiscard]] std::string guard_note();

}  // namespace poe2::game
