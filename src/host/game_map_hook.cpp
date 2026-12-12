// The game map's hooks (game/game_map.hpp): the minimap's reveal flush and
// MapView::draw, both on the game's render tasks.

#include "parts.hpp"

#include "game/game_map.hpp"
#include "game/image.hpp"

#include <atomic>
#include <cstdint>
#include <string>

namespace poe2::overlay {
namespace {

using FlushFn = std::uint64_t (*)(void* minimap, void* context);
using MapDrawFn = std::uint64_t (*)(void* map_view, void* arg);
FlushFn g_orig_flush = nullptr;
MapDrawFn g_orig_map_draw = nullptr;
poe2::game::GameMap g_map;
// Off after a fault in it.
std::atomic<bool> g_off{false};
// The arguments of the step running on this thread.
thread_local std::uintptr_t t_arg0 = 0;
thread_local std::uintptr_t t_arg1 = 0;

void step_flush() {
    g_map.after_flush(t_arg0, t_arg1);
}

void step_before_draw() {
    g_map.before_draw(t_arg0);
}

void step_after_draw() {
    g_map.after_draw(t_arg0);
}

void step_unload() {
    g_map.unload();
}

int seh(void (*step)(), DWORD* code) {
    __try {
        step();
        return 1;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void run(void (*step)(), const char* name) {
    if (g_off.load()) {
        return;
    }
    DWORD code = 0;
    crash_probe_enter();
    const int ok = seh(step, &code);
    crash_probe_leave();
    if (ok == 0) {
        g_off.store(true);
        auto e = events().event("game_map");
        e.add("ok", false).add("why", std::string(name) + " raised").hex("code", code);
        events().write(std::move(e));
    }
}

std::uint64_t hk_flush(void* minimap, void* context) {
    HookScope in_hook;
    std::uint64_t r = 0;
    {
        GameCallScope game;
        r = g_orig_flush(minimap, context);
    }
    if (!g_unloading.load()) {
        t_arg0 = reinterpret_cast<std::uintptr_t>(minimap);
        t_arg1 = reinterpret_cast<std::uintptr_t>(context);
        run(&step_flush, "flush");
    }
    return r;
}

std::uint64_t hk_map_draw(void* map_view, void* arg) {
    HookScope in_hook;
    const bool ours = !g_unloading.load();
    t_arg0 = reinterpret_cast<std::uintptr_t>(map_view);
    if (ours) {
        run(&step_before_draw, "before map draw");
    }
    std::uint64_t r = 0;
    {
        GameCallScope game;
        r = g_orig_map_draw(map_view, arg);
    }
    if (ours) {
        t_arg0 = reinterpret_cast<std::uintptr_t>(map_view);
        run(&step_after_draw, "after map draw");
    }
    return r;
}

}  // namespace

void hook_game_map() {
    std::string why;
    const poe2::game::MapSites* s = poe2::game::map_sites(&why);
    auto e = host_event("game_map_hook", s != nullptr);
    if (s == nullptr) {
        e.add("why", why);
    } else {
        hook_fn(reinterpret_cast<void*>(s->flush_reveals), reinterpret_cast<void*>(&hk_flush),
                reinterpret_cast<void**>(&g_orig_flush), "minimap flush reveals");
        hook_fn(reinterpret_cast<void*>(s->map_view_draw), reinterpret_cast<void*>(&hk_map_draw),
                reinterpret_cast<void**>(&g_orig_map_draw), "MapView draw");
        e.hex("flush_reveals", poe2::game::rva(s->flush_reveals))
            .hex("render_reveal", poe2::game::rva(s->render_reveal))
            .hex("viewport_rect", poe2::game::rva(s->viewport_rect))
            .hex("map_view_draw", poe2::game::rva(s->map_view_draw));
    }
    events().write(std::move(e));
}

void game_map_unload() {
    run(&step_unload, "unload");
}

}  // namespace poe2::overlay
