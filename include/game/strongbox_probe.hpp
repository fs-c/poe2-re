#pragma once

// Probe (to remove once a strongbox's states are known): logs what changes in
// a strongbox's memory as it goes from ready, to its encounter, to done.
//
// A strongbox is an entity with a Chest or a MinimapIcon component whose
// metadata path holds "strongbox". On first sight a "strongbox" event has its
// path, the map it is in and every component (name, vtable, the first kBytes
// bytes in hex). Then
// a "strongbox_change" event, at most once a second per component, lists the
// u32 words that changed since the last one logged; "strongbox_map" when it
// moves between the entity maps or leaves them.

#include "game/access.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace poe2::game {

class StrongboxProbe {
   public:
    // Each read of the marks: every entity of the maps goes through see(),
    // then done() once.
    void see(ComponentIndex& index, std::uint32_t id, std::uintptr_t entity, bool active);
    void done();
    // A new area: forget every entity.
    void clear();

   private:
    struct Part {
        std::string name;  // a component's, or "entity"
        std::uintptr_t at = 0;
        std::vector<std::uint8_t> logged;  // as last logged
        double logged_at = 0.0;
    };
    struct Box {
        std::string path;
        bool active = true;
        bool seen = false;  // in this pass
        std::vector<Part> parts;
    };
    std::map<std::pair<std::uint32_t, std::uintptr_t>, Box> boxes_;
    // Entities already looked at that are not strongboxes.
    std::map<std::pair<std::uint32_t, std::uintptr_t>, bool> not_boxes_;
};

}  // namespace poe2::game
