#pragma once

// Walking the game's objects (docs/game/, include/game/offsets.hpp): the
// globals, containers in the game's memory, an entity's components, and the
// chain from the globals to the world and the local player. Every read is
// guarded (game/memory.hpp): what cannot be read comes back as 0 or empty.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace poe2::game {

// The RVA of the vtable of `object` (0 when it is not in the image).
[[nodiscard]] std::uint32_t vt_rva(std::uintptr_t object);

// The metadata path of an entity ("Metadata/Characters/...").
[[nodiscard]] std::string object_path(std::uintptr_t object);

// begin/end of a vector of pointers at `at`; empty when unreadable or longer
// than `max`.
[[nodiscard]] std::vector<std::uintptr_t> ptr_vector(std::uintptr_t at, std::size_t max = 4096);

// The {key, value} of a std::map<u32, T*> at `map`, in order, at most `max`.
// False when the tree is not readable as one.
bool map_values(std::uintptr_t map,
                std::size_t max,
                std::vector<std::pair<std::uint32_t, std::uintptr_t>>* out);

// Where the two globals are (their slots: read them for the objects), and the
// code sites they were found at. Found by pattern once; nothing when a
// pattern does not match once (`why` says which).
struct Globals {
    std::uintptr_t the_game = 0;        // &g_the_game
    std::uintptr_t session_holder = 0;  // &g_session_holder
    std::uintptr_t the_game_site = 0;
    std::uintptr_t session_holder_site = 0;
};
[[nodiscard]] const Globals* globals(std::string* why);

// From the globals to the local player, as far as it goes (0 from where a
// link is missing). No vtable is checked: the capture does that.
struct Roots {
    std::uintptr_t the_game = 0;
    std::uintptr_t in_game = 0;  // the InGameState
    std::uintptr_t world = 0;    // its ClientGameWorld
    std::uintptr_t ui_root = 0;
    std::uintptr_t camera_controller = 0;
    std::uintptr_t game_session = 0;
    std::uintptr_t instance_session = 0;  // the first local player's
    std::uintptr_t player = 0;            // its entity
};
[[nodiscard]] Roots read_roots();

// The control's visible flag (UI::Controls::Control +0x168, 0x800).
[[nodiscard]] bool control_visible(std::uintptr_t control);

// The Esc menu's PauseScreen (TheGame's EscapeState), 0 when unreadable.
[[nodiscard]] std::uintptr_t pause_screen(std::uintptr_t the_game);

// An entity's components: the name literal each is registered under, and the
// component.
struct NamedComponent {
    std::string name;
    std::uintptr_t component = 0;
};
// Every component of `entity`; nothing when its type's index is unreadable.
[[nodiscard]] std::optional<std::vector<NamedComponent>> components(std::uintptr_t entity);

// Component lookup by name for many entities: each GameObjectType's index
// read once. Types live as long as their area: clear() on an area change.
class ComponentIndex {
   public:
    // The component of `entity` named `name`, 0 when it has none.
    [[nodiscard]] std::uintptr_t find(std::uintptr_t entity, std::string_view name);
    // The names of `entity`'s components (empty when unreadable).
    [[nodiscard]] const std::vector<std::pair<std::string, int>>& names(std::uintptr_t entity);
    void clear() { by_type_.clear(); }

   private:
    std::unordered_map<std::uintptr_t, std::vector<std::pair<std::string, int>>> by_type_;
};

}  // namespace poe2::game
