// The hooks on the game's render tasks: the game map's (game/game_map.hpp),
// the minimap's reveal flush and MapView::draw; the world view's
// (game/world_view.hpp), the in-game state's render_ui.

#include "parts.hpp"

#include "game/game_map.hpp"
#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"
#include "game/world_view.hpp"

#include <atomic>
#include <cstdint>
#include <string>

namespace poe2::overlay {
namespace {

using FlushFn = std::uint64_t (*)(void* minimap, void* context);
using MapDrawFn = std::uint64_t (*)(void* map_view, void* arg);
using RenderUiFn = void (*)(void* in_game_state);
FlushFn g_orig_flush = nullptr;
MapDrawFn g_orig_map_draw = nullptr;
RenderUiFn g_orig_render_ui = nullptr;
poe2::game::GameMap g_map;
poe2::game::WorldView g_world;

// A feature off after a fault in it, and the event that says so.
struct Feature {
    std::atomic<bool> off{false};
    const char* event;
};
Feature g_map_feature{.event = "game_map"};
Feature g_world_feature{.event = "world_view"};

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

void step_before_ui() {
    g_world.before_ui(t_arg0);
}

int seh(void (*step)(), DWORD* code) {
    __try {
        step();
        return 1;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void run(Feature& feature, void (*step)(), const char* name) {
    if (feature.off.load()) {
        return;
    }
    DWORD code = 0;
    crash_probe_enter();
    const int ok = seh(step, &code);
    crash_probe_leave();
    if (ok == 0) {
        feature.off.store(true);
        auto e = events().event(feature.event);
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
        run(g_map_feature, &step_flush, "flush");
    }
    return r;
}

std::uint64_t hk_map_draw(void* map_view, void* arg) {
    HookScope in_hook;
    const bool ours = !g_unloading.load();
    t_arg0 = reinterpret_cast<std::uintptr_t>(map_view);
    if (ours) {
        run(g_map_feature, &step_before_draw, "before map draw");
    }
    std::uint64_t r = 0;
    {
        GameCallScope game;
        r = g_orig_map_draw(map_view, arg);
    }
    if (ours) {
        t_arg0 = reinterpret_cast<std::uintptr_t>(map_view);
        run(g_map_feature, &step_after_draw, "after map draw");
    }
    return r;
}

void hk_render_ui(void* in_game_state) {
    HookScope in_hook;
    if (!g_unloading.load()) {
        t_arg0 = reinterpret_cast<std::uintptr_t>(in_game_state);
        run(g_world_feature, &step_before_ui, "before render_ui");
    }
    GameCallScope game;
    g_orig_render_ui(in_game_state);
}

}  // namespace

void hook_render() {
    namespace g = poe2::game;
    std::string why;
    const g::MapSites* s = g::map_sites(&why);
    std::uintptr_t render_ui = 0;
    if (s != nullptr) {
        render_ui =
            g::read_ptr(g::image().base + g::off::kVtInGameState + g::off::kInGameRenderUiSlot * 8);
        if (g::rva(render_ui) == 0) {
            why = "InGameState's render_ui slot is not code of the game";
        }
    }
    const bool ok = s != nullptr && g::rva(render_ui) != 0;
    auto e = host_event("render_hooks", ok);
    if (!ok) {
        e.add("why", why);
        events().write(std::move(e));
        return;
    }
    hook_fn(reinterpret_cast<void*>(s->flush_reveals), reinterpret_cast<void*>(&hk_flush),
            reinterpret_cast<void**>(&g_orig_flush), "minimap flush reveals");
    hook_fn(reinterpret_cast<void*>(s->map_view_draw), reinterpret_cast<void*>(&hk_map_draw),
            reinterpret_cast<void**>(&g_orig_map_draw), "MapView draw");
    hook_fn(reinterpret_cast<void*>(render_ui), reinterpret_cast<void*>(&hk_render_ui),
            reinterpret_cast<void**>(&g_orig_render_ui), "InGameState render_ui");
    e.hex("flush_reveals", g::rva(s->flush_reveals))
        .hex("render_reveal", g::rva(s->render_reveal))
        .hex("viewport_rect", g::rva(s->viewport_rect))
        .hex("map_view_draw", g::rva(s->map_view_draw))
        .hex("render_ui", g::rva(render_ui));
    events().write(std::move(e));
}

void render_unload() {
    run(g_map_feature, &step_unload, "unload");
}

}  // namespace poe2::overlay
