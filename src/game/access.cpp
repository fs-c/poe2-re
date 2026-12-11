#include "game/access.hpp"

#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"
#include "game/pattern.hpp"

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

// The type's component index: {name literal's text, index into the entity's
// components}. Empty when unreadable.
std::vector<std::pair<std::string, int>> read_index(uintptr_t type) {
    std::vector<std::pair<std::string, int>> out;
    const uintptr_t begin = read_ptr(type + o::kTypeComponentIndex);
    const uintptr_t end = read_ptr(type + o::kTypeComponentIndex + 8);
    if (begin == 0 || end < begin || (end - begin) / o::kComponentIndexEntry > 256) {
        return out;
    }
    for (uintptr_t p = begin; p < end; p += o::kComponentIndexEntry) {
        const auto name = read_cstr(read_ptr(p), 64);
        const auto index = read<std::int32_t>(p + 8);
        if (!name || !index || *index < 0) {
            out.clear();
            return out;
        }
        out.emplace_back(*name, *index);
    }
    return out;
}

uintptr_t entity_type(uintptr_t entity) {
    return read_ptr(read_ptr(entity + o::kObjectType) + o::kResourceData);
}

}  // namespace

std::uint32_t vt_rva(uintptr_t object) {
    return rva(read_ptr(object));
}

std::string object_path(uintptr_t object) {
    return read_wstring(read_ptr(object + o::kObjectType) + o::kResourcePath).value_or("?");
}

std::vector<uintptr_t> ptr_vector(uintptr_t at, std::size_t max) {
    const uintptr_t b = read_ptr(at);
    const uintptr_t en = read_ptr(at + 8);
    std::vector<uintptr_t> out;
    if (b == 0 || en < b || (en - b) % 8 != 0 || (en - b) / 8 > max) {
        return out;
    }
    out.resize((en - b) / 8);
    if (!out.empty() && !read_bytes(b, out.data(), out.size() * 8)) {
        out.clear();
    }
    return out;
}

bool map_values(uintptr_t map,
                std::size_t max,
                std::vector<std::pair<std::uint32_t, uintptr_t>>* out) {
    const uintptr_t head = read_ptr(map);
    const auto size = read<std::uint64_t>(map + o::kMapSize);
    if (head == 0 || !size || *size > max) {
        return false;
    }
    std::vector<uintptr_t> stack;
    uintptr_t node = read_ptr(head + o::kNodeParent);  // the root
    const auto nil = [](uintptr_t n) {
        return n == 0 || read<std::uint8_t>(n + o::kNodeIsNil).value_or(1) != 0;
    };
    while ((!nil(node) || !stack.empty()) && out->size() <= *size) {
        while (!nil(node)) {
            stack.push_back(node);
            node = read_ptr(node + o::kNodeLeft);
            if (stack.size() > 64) {
                return false;  // deeper than a red-black tree of that size
            }
        }
        node = stack.back();
        stack.pop_back();
        out->emplace_back(read<std::uint32_t>(node + o::kNodeKey).value_or(0),
                          read_ptr(node + o::kNodeValue));
        node = read_ptr(node + o::kNodeRight);
    }
    return out->size() == *size;
}

const Globals* globals(std::string* why) {
    static std::optional<Globals> found;
    if (found) {
        return &*found;
    }
    Globals g;
    const auto slot = [&](std::string_view aob, uintptr_t* site, uintptr_t* at, const char* name) {
        std::string w;
        const auto s = find_unique(aob, &w);
        const auto target = s ? rip_target(*s, o::kGlobalDisp, o::kGlobalInsnLen) : std::nullopt;
        if (!target) {
            *why += std::string(name) + ": " + (w.empty() ? "unreadable" : w) + "; ";
            return false;
        }
        *site = *s;
        *at = *target;
        return true;
    };
    const bool a = slot(o::kTheGameAob, &g.the_game_site, &g.the_game, "g_the_game");
    const bool b =
        slot(o::kSessionHolderAob, &g.session_holder_site, &g.session_holder, "g_session_holder");
    if (!a || !b) {
        return nullptr;
    }
    found = g;
    return &*found;
}

Roots read_roots() {
    Roots r;
    std::string why;
    const Globals* g = globals(&why);
    if (g == nullptr) {
        return r;
    }
    r.the_game = read_ptr(g->the_game);
    r.in_game = read_ptr(r.the_game + o::kTheGameInGameState);
    if (r.in_game != 0) {
        r.world = read_ptr(r.in_game + o::kInGameWorld);
        r.ui_root = read_ptr(r.in_game + o::kInGameUiRoot);
        r.camera_controller = read_ptr(r.in_game + o::kInGameCameraController);
    }
    r.game_session = read_ptr(read_ptr(g->session_holder) + o::kSessionHolderGameSession);
    if (r.game_session != 0) {
        const auto instances = ptr_vector(r.game_session + o::kGameSessionInstanceSessions, 16);
        r.instance_session = instances.empty() ? 0 : instances[0];
        const uintptr_t actor = read_ptr(r.instance_session + o::kInstanceSessionActor);
        r.player = actor != 0 ? read_ptr(actor + o::kComponentOwner) : 0;
    }
    return r;
}

bool control_visible(uintptr_t control) {
    return control != 0 &&
           (read<std::uint32_t>(control + o::kUiFlags).value_or(0) & o::kUiFlagVisible) != 0;
}

uintptr_t pause_screen(uintptr_t the_game) {
    const uintptr_t escape =
        read_ptr(the_game + o::kTheGameSlots + o::kTheGameSlotEscape * o::kSharedPtrSize);
    const uintptr_t stored = read_ptr(escape + o::kEscapeStatePauseScreen);
    return stored != 0 ? stored - o::kPauseScreenFromStored : 0;
}

std::optional<std::vector<NamedComponent>> components(uintptr_t entity) {
    const auto index = read_index(entity_type(entity));
    const auto comps = ptr_vector(entity + o::kObjectComponents, 256);
    if (index.empty() || comps.empty()) {
        return std::nullopt;
    }
    std::vector<NamedComponent> out;
    for (const auto& [name, i] : index) {
        if (static_cast<std::size_t>(i) >= comps.size()) {
            return std::nullopt;
        }
        out.push_back({name, comps[static_cast<std::size_t>(i)]});
    }
    return out;
}

const std::vector<std::pair<std::string, int>>& ComponentIndex::names(uintptr_t entity) {
    const uintptr_t type = entity_type(entity);
    auto it = by_type_.find(type);
    if (it == by_type_.end()) {
        it = by_type_.emplace(type, type != 0 ? read_index(type)
                                              : std::vector<std::pair<std::string, int>>{})
                 .first;
    }
    return it->second;
}

uintptr_t ComponentIndex::find(uintptr_t entity, std::string_view name) {
    for (const auto& [n, i] : names(entity)) {
        if (n == name) {
            const uintptr_t begin = read_ptr(entity + o::kObjectComponents);
            const uintptr_t end = read_ptr(entity + o::kObjectComponents + 8);
            const uintptr_t at = begin + static_cast<uintptr_t>(i) * 8;
            return at < end ? read_ptr(at) : 0;
        }
    }
    return 0;
}

}  // namespace poe2::game
