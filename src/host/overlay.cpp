#include "host/overlay.hpp"

#include "parts.hpp"

#include "base/event_log.hpp"
#include "game/access.hpp"
#include "game/image.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace poe2::overlay {

poe2::EventLog g_events;
std::atomic<bool> g_unloading{false};
std::atomic<int> g_in_hooks{0};
std::atomic<HWND> g_hwnd{nullptr};

namespace {

// How long uninstall waits for the threads in our hooks to leave them, and
// then for the last instructions after the count (the hook's return).
constexpr DWORD kDrainMs = 5000;
constexpr DWORD kDrainGraceMs = 20;

// How long prepare_overlay took, and its events: an older overlay may write
// the log until this one starts.
float g_prepare_ms = 0.0f;
poe2::HeldEvents g_prepare_events;
// events() is the event log from start to uninstall.
std::optional<poe2::EventScope> g_event_scope;

bool g_prepared = false;
bool g_started = false;

// Modules of the game's that the overlay has to live with (the API it draws
// with is in the "drawing" event: d3d11.dll and d3d12.dll are loaded by the
// dummy devices of prepare, this overlay's or an earlier one's).
struct GameModules {
    bool vulkan = false;  // the game renders with Vulkan: nothing is drawn
    bool steam_overlay = false;
};
std::optional<GameModules> g_game_modules;

HMODULE module_from_addr(const void* p) {
    HMODULE mod = nullptr;
    if (p == nullptr) {
        return nullptr;
    }
    GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        static_cast<LPCSTR>(p), &mod);
    return mod;
}

// True once no thread is in one of our hooks (the hooks out of the way, so
// none comes in).
bool drain_hooks() {
    const auto from = GetTickCount64();
    while (g_in_hooks.load(std::memory_order_acquire) != 0) {
        if (GetTickCount64() - from >= kDrainMs) {
            return false;
        }
        Sleep(1);
    }
    Sleep(kDrainGraceMs);
    return true;
}

// start_overlay failing: what it set up taken out again, and the overlay
// failed. A step that faults is taken care of by DllMain's guard.
bool start_failed(const char* why) {
    auto e = host_event("start", false);
    e.add("why", why);
    events().write(std::move(e));
    uninstall_overlay();
    report(Status::Failed, why);
    return false;
}

}  // namespace

const char* file_base(const char* path) {
    const char* base = path;
    for (const char* s = path; *s != '\0'; ++s) {
        if (*s == '\\' || *s == '/') {
            base = s + 1;
        }
    }
    return base;
}

std::string code_name(const void* p) {
    const HMODULE mod = module_from_addr(p);
    if (mod == nullptr) {
        return std::format("{}", p);
    }
    char path[MAX_PATH]{};
    GetModuleFileNameA(mod, path, MAX_PATH);
    return std::format("{}+0x{:x}", file_base(path),
                       reinterpret_cast<std::uintptr_t>(p) - reinterpret_cast<std::uintptr_t>(mod));
}

poe2::Event host_event(const char* what, bool ok) {
    auto e = events().event("host");
    e.add("what", what).add("ok", ok);
    return e;
}

bool prepare_overlay() {
    // Its events wait for the event log, which opens at start.
    const poe2::EventScope held(g_prepare_events);
    const auto from = std::chrono::steady_clock::now();
    if (!g_game_modules) {
        g_game_modules = GameModules{
            GetModuleHandleW(L"vulkan-1.dll") != nullptr,
            GetModuleHandleW(L"GameOverlayRenderer64.dll") != nullptr,
        };
    }
    if (!poe2::game::image_init()) {
        auto e = host_event("prepare", false);
        e.add("why", "the game's image headers are unreadable");
        events().write(std::move(e));
        return false;
    }
    {
        // The globals' patterns, scanned here rather than on the first frame.
        // Not finding them leaves the overlay up: it says so where it reads.
        std::string why;
        const auto* g = poe2::game::globals(&why);
        auto e = host_event("globals", g != nullptr);
        if (g == nullptr) {
            e.add("why", why);
        } else {
            e.hex("g_the_game", poe2::game::rva(g->the_game));
            e.hex("g_session_holder", poe2::game::rva(g->session_holder));
        }
        events().write(std::move(e));
    }
    present_prepare();
    hooks_clear_planned();
    if (!hook_present_dummies()) {
        return false;
    }
    hook_render();
    hook_ui();
    g_prepare_ms =
        std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - from).count();
    g_prepared = true;
    report(Status::Prepared);
    return true;
}

bool start_overlay() {
    if (g_started) {
        report(Status::Failed, "started twice");
        return false;
    }
    if (!g_prepared) {
        report(Status::Failed, "started before it was prepared");
        return false;
    }
    g_started = true;
    const auto from = std::chrono::steady_clock::now();
    const auto dir = poe2::default_event_dir();
    if (dir.empty() || !g_events.start(dir, poe2::LogProcess::current())) {
        return start_failed("the event log could not be started (beside the DLL, events/)");
    }
    g_event_scope.emplace(g_events);
    g_prepare_events.release(g_events);
    {
        const poe2::game::Image& image = poe2::game::image();
        auto e = host_event("start");
        e.add("pid", static_cast<std::uint32_t>(GetCurrentProcessId()));
        e.hex("image_base", image.base).hex("image_size", image.size);
        e.hex("image_timestamp", image.timestamp);
        const GameModules& m = *g_game_modules;
        e.add("vulkan", m.vulkan).add("steam_overlay", m.steam_overlay);
        events().write(std::move(e));
    }
    // The older overlay has taken its filter out by now (it released).
    crash_filter_install();
    g_unloading.store(false);
    const char* why = nullptr;
    if (!hooks_start(&why)) {
        return start_failed(why);
    }
    auto e = host_event("hooks_enabled");
    e.add("prepare_ms", g_prepare_ms);
    e.add("start_ms", std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() -
                                                               from)
                          .count());
    events().write(std::move(e));
    ui_started();
    report(Status::Hooked);
    return true;
}

bool uninstall_overlay() {
    if (!g_prepared && !g_started) {
        return true;
    }
    events().write(host_event("uninstall"));
    // The panel's controls out of the game while the hooks still run.
    ui_unload();
    g_unloading.store(true);
    // No thread comes into a hook from here on: the game calls its own
    // functions again, and the window its own procedure.
    hooks_disable();
    const bool window_ours = input_unsubclass();
    if (!drain_hooks()) {
        const char* why =
            "unload: a game thread stayed in one of the overlay's hooks: the DLL stays loaded";
        auto e = host_event("uninstall", false);
        e.add("why", why).add("in_hooks", g_in_hooks.load());
        events().write(std::move(e));
        report(Status::Failed, why);
        return false;
    }
    render_unload();
    hooks_release();
    // No frame or window message reaches the log any more.
    g_event_scope.reset();
    g_events.stop();
    present_shutdown();
    crash_filter_uninstall();
    g_prepared = false;
    g_started = false;
    if (!window_ours) {
        report(Status::Failed,
               "unload: the game window's procedure is no longer ours: the DLL stays loaded");
        return false;
    }
    return true;
}

}  // namespace poe2::overlay
