// The hooks for the overlay's own UI, built of the game's controls
// (ui/native_panel.hpp): the game's file reads (game/game_files.hpp), our .ui
// files served; the in-game UI root's update, where the panel is made and
// kept; its key handler, where Esc closes the panel; the events of its
// controls (game/ui_controls.hpp), dispatched here.

#include "parts.hpp"

#include "game/game_files.hpp"
#include "game/image.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"
#include "game/pattern.hpp"
#include "game/ui_controls.hpp"
#include "ui/native_panel.hpp"

#include <atomic>
#include <cstdint>
#include <exception>
#include <string>

namespace poe2::overlay {
namespace {

namespace g = poe2::game;
namespace gu = poe2::game::ui;

struct PathView {
    const wchar_t* data;
    std::size_t size;
};
using ReadAllFn = void (*)(void* streambuf, PathView* path, char raw, char no_throw);
using UiUpdateFn = std::uint64_t (*)(void* ui_root, float a, float b);
using UiKeyFn = void (*)(void* ui_root, void* a, std::uint8_t* key_event);
ReadAllFn g_orig_read_all = nullptr;
UiUpdateFn g_orig_ui_update = nullptr;
UiKeyFn g_orig_ui_key = nullptr;
const g::FileSites* g_files = nullptr;
const gu::ControlSites* g_controls = nullptr;

// The panel off after a fault (or a throw) in it.
std::atomic<bool> g_off{false};

// Uninstall asks for the panel to be taken down in the UI root's update, and
// waits for it (ui_unload).
std::atomic<bool> g_take_down{false};
std::atomic<bool> g_taken_down{false};
// How long uninstall waits for it: the UI root updates every frame while in
// the game.
constexpr DWORD kTakeDownMs = 1500;

// The step running on this thread, and what it raised.
thread_local std::uintptr_t t_ui_root = 0;
thread_local std::uintptr_t t_id = 0;
thread_local std::uintptr_t t_arg = 0;
thread_local std::string t_thrown;
thread_local bool t_closed = false;

void step_update() {
    if (g_take_down.load()) {
        ui::native::take_down(*g_controls, t_ui_root);
        g_taken_down.store(true);
        return;
    }
    ui::native::update(*g_controls, t_ui_root);
}

void step_escape() {
    t_closed = ui::native::close_on_escape(*g_controls);
}

void step_event() {
    ui::native::on_event(*g_controls, t_id, t_arg);
}

// The message of a C++ exception: what() (std::exception's vslot 1; the
// game's errors derive from it too, as ours do).
int filter(EXCEPTION_POINTERS* ep, DWORD* code) {
    const EXCEPTION_RECORD* r = ep->ExceptionRecord;
    *code = r->ExceptionCode;
    t_thrown.clear();
    constexpr DWORD kCxxException = 0xE06D7363;
    if (r->ExceptionCode == kCxxException && r->NumberParameters >= 3) {
        const auto* object = reinterpret_cast<const std::exception*>(r->ExceptionInformation[1]);
        if (object != nullptr && g::read_ptr(reinterpret_cast<std::uintptr_t>(object)) != 0) {
            if (const char* what = object->what()) {
                t_thrown = g::read_cstr(reinterpret_cast<std::uintptr_t>(what), 2000)
                               .value_or(std::string());
            }
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

int seh(void (*step)(), DWORD* code) {
    __try {
        step();
        return 1;
    } __except (filter(GetExceptionInformation(), code)) {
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
        auto e = events().event("native_ui");
        e.add("ok", false).add("why", std::string(name) + " raised").hex("code", code);
        if (!t_thrown.empty()) {
            e.add("thrown", t_thrown);
        }
        events().write(std::move(e));
    }
}

void dispatch(std::uintptr_t id, std::uintptr_t arg) {
    HookScope in_hook;
    if (g_unloading.load()) {
        return;
    }
    t_id = id;
    t_arg = arg;
    run(&step_event, "an event");
}

void hk_read_all(void* streambuf, PathView* path, char raw, char no_throw) {
    HookScope in_hook;
    if (!g_unloading.load() && path != nullptr &&
        g::serve_read(reinterpret_cast<std::uintptr_t>(streambuf),
                      std::wstring_view(path->data, path->size))) {
        return;
    }
    GameCallScope game;
    g_orig_read_all(streambuf, path, raw, no_throw);
}

std::uint64_t hk_ui_update(void* ui_root, float a, float b) {
    HookScope in_hook;
    if (!g_unloading.load()) {
        t_ui_root = reinterpret_cast<std::uintptr_t>(ui_root);
        run(&step_update, "the UI root's update");
    }
    GameCallScope game;
    return g_orig_ui_update(ui_root, a, b);
}

// Esc closes the panel before the game sees the key (which would close a
// window of its own, or open the Esc menu).
void hk_ui_key(void* ui_root, void* a, std::uint8_t* ev) {
    HookScope in_hook;
    namespace o = g::off;
    if (!g_unloading.load() && ev != nullptr && ev[o::kKeyEventHandled] == 0 &&
        *reinterpret_cast<const std::int32_t*>(ev + o::kKeyEventKey) == VK_ESCAPE &&
        ev[o::kKeyEventIgnoreEscape] == 0) {
        t_closed = false;
        run(&step_escape, "Esc");
        if (t_closed) {
            ev[o::kKeyEventHandled] = 1;
            return;
        }
    }
    GameCallScope game;
    g_orig_ui_key(ui_root, a, ev);
}

}  // namespace

void hook_ui() {
    std::string why;
    g_files = g::file_sites(&why);
    g_controls = g_files != nullptr ? gu::control_sites(&why) : nullptr;
    std::uintptr_t ui_update = 0;
    if (g_controls != nullptr) {
        ui_update = g::read_ptr(g::image().base + g::off::kVtUserInterface +
                                g::off::kUiRootOnUpdateSlot * 8);
        if (g::rva(ui_update) == 0) {
            why = "the UI root's OnUpdate slot is not code of the game";
        }
    }
    std::uintptr_t ui_key = 0;
    if (g_controls != nullptr && g::rva(ui_update) != 0) {
        std::string w;
        const auto site = g::find_unique(g::off::kUiRootKeyHandlerSiteAob, &w);
        const auto target = site ? g::rip_target(*site + g::off::kUiRootKeyHandlerSiteLea,
                                                 g::off::kLeaDisp, g::off::kLeaLen)
                                 : std::nullopt;
        if (target) {
            ui_key = *target;
        } else {
            why = "the UI root's key handler: " + (site ? std::string("unreadable") : w);
        }
    }
    const bool ok = g_controls != nullptr && g::rva(ui_update) != 0 && ui_key != 0 &&
                    gu::delegates_init(&why);
    auto e = host_event("ui_hooks", ok);
    if (!ok) {
        e.add("why", why);
        events().write(std::move(e));
        g_controls = nullptr;
        return;
    }
    ui::native::serve_files();
    hook_fn(reinterpret_cast<void*>(g_files->open_read_all), reinterpret_cast<void*>(&hk_read_all),
            reinterpret_cast<void**>(&g_orig_read_all), "file_open_read_all");
    hook_fn(reinterpret_cast<void*>(ui_update), reinterpret_cast<void*>(&hk_ui_update),
            reinterpret_cast<void**>(&g_orig_ui_update), "ui_root_update");
    hook_fn(reinterpret_cast<void*>(ui_key), reinterpret_cast<void*>(&hk_ui_key),
            reinterpret_cast<void**>(&g_orig_ui_key), "ui_root_key");
    e.hex("open_read_all", g::rva(g_files->open_read_all))
        .hex("ui_update", g::rva(ui_update))
        .hex("ui_key", g::rva(ui_key))
        .hex("load_ui_file", g::rva(g_controls->load_ui_file));
    events().write(std::move(e));
}

void ui_started() {
    if (g_controls != nullptr) {
        g_take_down.store(false);
        g_taken_down.store(false);
        g_off.store(false);
        gu::set_dispatch(&dispatch);
    }
}

void ui_unload() {
    if (g_controls == nullptr || g_orig_ui_update == nullptr || !hooks_started()) {
        return;
    }
    g_take_down.store(true);
    const auto from = GetTickCount64();
    while (!g_taken_down.load() && !g_off.load() && GetTickCount64() - from < kTakeDownMs) {
        Sleep(5);
    }
    // From here an entry the game still has (the panel was not taken down: no
    // update ran) does nothing.
    gu::set_dispatch(nullptr);
    auto e = host_event("ui_unload", g_taken_down.load());
    if (!g_taken_down.load()) {
        e.add("why", g_off.load() ? "the panel was off" : "no update of the UI root ran");
    }
    events().write(std::move(e));
}

}  // namespace poe2::overlay
