#pragma once

// The overlay's parts, between themselves (src/host). host/overlay.hpp is
// what the loader and DllMain see.
//
//   overlay.cpp     the lifecycle: prepare, start, uninstall
//   hooks.cpp       MinHook: hooks planned while preparing, created at start
//   present.cpp     the Present and ResizeBuffers hooks: the ImGui frame
//   dx11.cpp        drawing it with D3D11
//   dx12.cpp        drawing it with D3D12 (the game's command queue found)
//   input.cpp       the game window's subclass: input to ImGui
//   game_image.cpp  the game's executable as loaded (base, size, build)
//
// Threads: the loader's remote threads (prepare, start, uninstall), the
// game's render thread (Present), its window thread (the window procedure).

#include "base/event_log.hpp"
#include "host/crash.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <dxgi1_5.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace poe2::overlay {

// ---- Shared state (overlay.cpp) --------------------------------------------

// Started and stopped with the overlay (its thread cannot be joined from
// DllMain's static destructors).
extern poe2::EventLog g_events;

// Uninstall has begun: every hook passes straight on to the game.
extern std::atomic<bool> g_unloading;

// Threads inside one of our hooks (the window procedure included), the call
// passed on to the game too: the DLL may go only once this is 0 with the
// hooks out of the game's way.
extern std::atomic<int> g_in_hooks;

// First in every hook. Not in a function with a __try (MSVC: no object
// unwinding there); a fault that escapes the hook leaves the count up, and
// the DLL then stays loaded (uninstall fails rather than free it).
struct HookScope {
    HookScope() { g_in_hooks.fetch_add(1, std::memory_order_acq_rel); }
    ~HookScope() { g_in_hooks.fetch_sub(1, std::memory_order_acq_rel); }
    HookScope(const HookScope&) = delete;
    HookScope& operator=(const HookScope&) = delete;
};

// Around a call a hook passes on to the game: the game's own faults (and its
// drivers', which some raise and catch as they go) are not ours to record.
struct GameCallScope {
    GameCallScope() { crash_probe_enter(); }
    ~GameCallScope() { crash_probe_leave(); }
    GameCallScope(const GameCallScope&) = delete;
    GameCallScope& operator=(const GameCallScope&) = delete;
};

// The game window, once ImGui is up on it (present.cpp); null before.
extern std::atomic<HWND> g_hwnd;

// "<module>+0x<rva>" for a code address; the file name of a path.
std::string code_name(const void* p);
const char* file_base(const char* path);
// A "host" event: `what` the host did (loading, hooks, the window, the
// renderer), `ok` false when it failed; the caller adds the rest, and writes
// it to events().
[[nodiscard]] poe2::Event host_event(const char* what, bool ok = true);

// ---- game_image.cpp --------------------------------------------------------

// The game's executable as loaded. Offsets into it are RVAs (address - base),
// as in the IDA database of samples/ (docs/reversing.md).
struct GameImage {
    std::uintptr_t base = 0;
    std::uint32_t size = 0;        // SizeOfImage
    std::uint32_t timestamp = 0;   // the PE header's TimeDateStamp: the build
    std::uint32_t text_rva = 0;    // .text
    std::uint32_t text_size = 0;
};
// Read once from the process's main module (prepare). False when its headers
// cannot be read.
bool game_image_init();
[[nodiscard]] const GameImage& game_image();

// ---- hooks.cpp -------------------------------------------------------------

// Before hooks_start, planned (MinHook copies the target's first bytes into
// the trampoline, so hooks are created only once an older overlay has taken
// its own out); after it, created (not enabled: hook_enable). A target
// hooked already (both dummy swapchains can share a function) is left as it
// is.
bool hook_fn(void* target, void* detour, void** orig, const char* name);
// `orig` is some hook's trampoline.
bool claimed(void* const* orig);
void hooks_clear_planned();
// MinHook up, every planned hook created and enabled. False (logged, `why`
// set) when one of those fails; hooks_release then takes out what is in.
bool hooks_start(const char** why);
[[nodiscard]] bool hooks_started();
// A hook created after hooks_start (a game function found late), enabled.
bool hook_enable(void* target, const char* name);
// Every hook out of the game's way: calls go straight to the game. The
// trampolines stay (a thread inside a hook still returns through them).
void hooks_disable();
// MinHook down, the trampolines freed: only once no thread is in a hook.
void hooks_release();

// Hooks vtable slot `index` into the first free trampoline of `orig`, with
// that trampoline's detour (two per method: the D3D11 and D3D12 dummy
// swapchains can have different vtables).
template <typename Fn>
bool hook_slot(void** vt, UINT index, Fn (&orig)[2], Fn detour0, Fn detour1,
               const char* name) {
    const auto slot = [&](int i) { return reinterpret_cast<void**>(&orig[i]); };
    const int i = claimed(slot(0)) ? 1 : 0;
    if (vt == nullptr || claimed(slot(i))) {
        return claimed(slot(0));
    }
    return hook_fn(vt[index], reinterpret_cast<void*>(i == 0 ? detour0 : detour1), slot(i),
                   name);
}

// ---- present.cpp -----------------------------------------------------------

// The locks, once.
void present_prepare();
// The D3D11 and D3D12 Present and ResizeBuffers methods, found on dummy
// swapchains and planned as hooks. False when neither is.
bool hook_present_dummies();
// The Present and ResizeBuffers hooks on a dummy swapchain's vtable.
void hook_present_on_swap(IDXGISwapChain* swap, IDXGISwapChain1* sc1, const char* api);
// ImGui and the renderers down. Only with no thread in a hook.
void present_shutdown();

// The ImGui lock: ImGui's state is the Present thread's (the frame) and the
// window thread's (input, the hit test). Held by the Present thread over the
// frame, by the window thread over what it does with ImGui.
void imgui_lock_enter();
void imgui_lock_leave();
bool imgui_lock_try();
// ImGui is up (its context, a renderer, the window subclassed). Under the
// ImGui lock.
[[nodiscard]] bool imgui_up();

// What the frame loop has seen, for the panel (Present thread).
struct FrameStats {
    std::uint64_t frames = 0;  // frames drawn by the overlay
    double fps = 0.0;          // over the last second
    const char* api = "none";  // "d3d11", "d3d12"
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};
[[nodiscard]] const FrameStats& frame_stats();

// ---- dx11.cpp / dx12.cpp ---------------------------------------------------

bool hook_d3d11_dummy(HWND dummy);
bool dx11_init(IDXGISwapChain* swap);
void dx11_render(IDXGISwapChain* swap);
void dx11_drop_buffers();
void dx11_shutdown();

bool hook_d3d12_dummy(HWND dummy);
// The game's DIRECT command queue for `swap` (ImGui draws on it), found at
// the offset learned on the dummy swapchain. False when it is not there: the
// overlay is failed (it cannot draw), once.
bool dx12_queue(IDXGISwapChain* swap);
bool dx12_init(IDXGISwapChain* swap);
void dx12_render(IDXGISwapChain* swap);
// After a fault in the frame: the command list left open is closed.
void dx12_after_fault();
// Drains the queue and lets go of the back buffers (before a resize).
void dx12_drop_buffers();
void dx12_shutdown();

// ---- input.cpp -------------------------------------------------------------

// The game window's procedure is ours. False (logged) when it cannot be set.
bool input_subclass(HWND hwnd);
// The window's own procedure back. False when another went in after ours:
// ours stays in its chain, so the DLL must stay.
bool input_unsubclass();

}  // namespace poe2::overlay
