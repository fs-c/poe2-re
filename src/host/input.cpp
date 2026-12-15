#include "parts.hpp"

#include "game/game_map.hpp"
#include "ui/panel.hpp"

#include "base/event_log.hpp"

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_internal.h"

#include <atomic>
#include <cstring>
#include <utility>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wparam,
                                                             LPARAM lparam);

namespace poe2::overlay {
namespace {

// The subclassed window and its own procedure.
HWND g_window = nullptr;
WNDPROC orig_wndproc = nullptr;

// A guard act for the window thread (post_act): wparam the Act, lparam the
// pool's fraction (float bits).
constexpr UINT kActMsg = WM_APP + 0x72;
// Set after a fault in an act: no more are done.
std::atomic<bool> g_acts_off{false};
// A mouse button went down over the overlay and is not up yet.
std::atomic<bool> g_ui_mouse{false};

LRESULT CALLBACK overlay_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

// The window's own procedure, a probe: the game's faults are not ours.
LRESULT pass_on(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    GameCallScope game;
    return CallWindowProcW(orig_wndproc, hwnd, msg, wparam, lparam);
}

// The ImGui lock, from the window thread. The Present thread holds it over a
// frame, during which ImGui may send this window a message (the clipboard's
// owner told it was emptied, the IME told where to show): such a message
// waits for this thread to take it in. So while waiting for the lock, this
// thread takes in messages sent from other threads (which overlay_wndproc
// passes on without the lock).
void lock_imgui_from_window() {
    while (!imgui_lock_try()) {
        MSG m;
        PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        MsgWaitForMultipleObjectsEx(0, nullptr, 1, QS_SENDMESSAGE, 0);
    }
}

bool client_to_imgui(HWND hwnd, LPARAM lparam, float* x, float* y) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int cw = rc.right - rc.left;
    const int ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0) {
        return false;
    }
    const ImGuiIO& io = ImGui::GetIO();
    const float mx = static_cast<float>(static_cast<short>(LOWORD(lparam)));
    const float my = static_cast<float>(static_cast<short>(HIWORD(lparam)));
    *x = mx * (io.DisplaySize.x / static_cast<float>(cw));
    *y = my * (io.DisplaySize.y / static_cast<float>(ch));
    return true;
}

// Under the ImGui lock, with ImGui up: the mouse is over one of the
// overlay's windows (one that takes input).
bool imgui_hit_test(HWND hwnd, UINT msg, LPARAM lparam) {
    if (!poe2::ui::visible()) {
        return false;
    }
    LPARAM client_lp = lparam;
    if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) {
        POINT pt{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
        ScreenToClient(hwnd, &pt);
        client_lp = MAKELPARAM(pt.x, pt.y);
    }
    float x = 0.0f;
    float y = 0.0f;
    if (!client_to_imgui(hwnd, client_lp, &x, &y)) {
        return false;
    }
    const ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return false;
    }
    for (int i = ctx->Windows.Size - 1; i >= 0; --i) {
        const ImGuiWindow* w = ctx->Windows[i];
        if (w == nullptr || (!w->WasActive && !w->Active) || w->Hidden ||
            (w->Flags & ImGuiWindowFlags_NoInputs) != 0) {
            continue;
        }
        if (x >= w->Pos.x && x < w->Pos.x + w->Size.x && y >= w->Pos.y &&
            y < w->Pos.y + w->Size.y) {
            return true;
        }
    }
    return false;
}

bool is_mouse_msg(UINT msg) {
    return msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST;
}

// Sent by another thread (and waited for there): passed on without ImGui,
// which has no use for those, and which that thread may hold.
bool sent_from_another_thread() {
    return (InSendMessageEx(nullptr) & ISMEX_SEND) != 0;
}

// What ImGui made of a message.
struct ImGuiTake {
    bool over_ui = false;   // the mouse is over one of the overlay's windows
    bool dragging = false;  // a button that went down over one is held
    bool typing = false;    // a key, while an overlay text field has the keyboard
};

// Under the ImGui lock: the hit test, and the message to ImGui when it is
// the overlay's.
ImGuiTake take_to_imgui(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, bool mouse,
                        bool down) {
    ImGuiTake t;
    lock_imgui_from_window();
    if (!imgui_up()) {
        imgui_lock_leave();
        return t;
    }
    t.over_ui = mouse && imgui_hit_test(hwnd, msg, lparam);
    if (down && t.over_ui) {
        g_ui_mouse.store(true);
    }
    t.dragging = g_ui_mouse.load();
    const bool key = (msg >= WM_KEYFIRST && msg <= WM_KEYLAST);
    t.typing = key && ImGui::GetIO().WantTextInput;
    // A click outside an open popup still has to reach ImGui so the popup
    // closes, and it also has to reach the game.
    const ImGuiContext* ctx = ImGui::GetCurrentContext();
    const bool popup = ctx != nullptr && ctx->OpenPopupStack.Size > 0;
    const bool close_popup = popup && mouse && !t.over_ui;
    if (!mouse || t.over_ui || t.dragging || close_popup) {
        ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam);
    }
    imgui_lock_leave();
    return t;
}

int seh_perform(const poe2::game::ActRequest* request, DWORD* code) {
    __try {
        poe2::game::perform(*request);
        return 1;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// The game's functions, on this thread as the game calls them; a fault in
// them turns the acts off.
void perform_act(WPARAM wparam, LPARAM lparam) {
    if (g_acts_off.load()) {
        return;
    }
    poe2::game::ActRequest request;
    request.act = static_cast<poe2::game::Act>(wparam);
    const auto bits = static_cast<std::uint32_t>(lparam);
    std::memcpy(&request.at, &bits, sizeof(bits));
    DWORD code = 0;
    int ok = 0;
    {
        GameCallScope game;
        ok = seh_perform(&request, &code);
    }
    if (ok == 0) {
        g_acts_off.store(true);
        auto e = events().event("guard");
        e.add("what", poe2::game::act_name(request.act)).add("ok", false);
        e.add("why", "fault: acts off until the overlay is loaded again").hex("code", code);
        events().write(std::move(e));
    }
}

LRESULT CALLBACK overlay_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    HookScope in_hook;
    if (g_unloading.load()) {
        return msg == kActMsg ? 0 : pass_on(hwnd, msg, wparam, lparam);
    }
    if (msg == kActMsg) {
        perform_act(wparam, lparam);
        return 0;
    }
    if (sent_from_another_thread()) {
        return pass_on(hwnd, msg, wparam, lparam);
    }
    const bool mouse = is_mouse_msg(msg);
    const bool down = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
                      msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN || msg == WM_XBUTTONDOWN;
    const bool up = msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP ||
                    msg == WM_XBUTTONUP;
    const HWND cap_before = GetCapture();
    const ImGuiTake t = take_to_imgui(hwnd, msg, wparam, lparam, mouse, down);

    if (up) {
        g_ui_mouse.store(false);
    }
    if (down && !t.over_ui && GetCapture() == hwnd && cap_before != hwnd) {
        ReleaseCapture();
    }
    if ((t.over_ui && mouse) || t.typing) {
        return 0;
    }
    // Ctrl+wheel zooms the game's map while one is drawn.
    if (msg == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) != 0 &&
        poe2::game::map_zoom_wheel(GET_WHEEL_DELTA_WPARAM(wparam))) {
        return 0;
    }
    return pass_on(hwnd, msg, wparam, lparam);
}

}  // namespace

bool input_subclass(HWND hwnd) {
    SetLastError(0);
    const auto prev =
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&overlay_wndproc));
    if (prev == 0) {
        auto e = host_event("subclass", false);
        e.add("error", static_cast<std::uint32_t>(GetLastError()));
        events().write(std::move(e));
        return false;
    }
    orig_wndproc = reinterpret_cast<WNDPROC>(prev);
    g_window = hwnd;
    auto e = host_event("subclass");
    e.hex("hwnd", reinterpret_cast<std::uintptr_t>(hwnd));
    e.add("prev", code_name(reinterpret_cast<const void*>(orig_wndproc)));
    events().write(std::move(e));
    return true;
}

void post_act(const poe2::game::ActRequest& request) {
    const HWND hwnd = g_hwnd.load();
    if (hwnd == nullptr || g_acts_off.load()) {
        auto e = events().event("guard");
        e.add("what", poe2::game::act_name(request.act)).add("ok", false);
        e.add("why", hwnd == nullptr ? "no window" : "acts off after a fault");
        events().write(std::move(e));
        return;
    }
    std::uint32_t bits = 0;
    std::memcpy(&bits, &request.at, sizeof(bits));
    PostMessageW(hwnd, kActMsg, static_cast<WPARAM>(request.act), static_cast<LPARAM>(bits));
}

bool input_unsubclass() {
    if (g_window == nullptr) {
        return true;
    }
    const HWND hwnd = std::exchange(g_window, nullptr);
    if (!IsWindow(hwnd)) {
        return true;
    }
    const auto ours = reinterpret_cast<LONG_PTR>(&overlay_wndproc);
    if (GetWindowLongPtrW(hwnd, GWLP_WNDPROC) != ours) {
        // Another procedure went in after ours and calls it: taking ours out
        // would take that one out too, and leaving it means this DLL stays.
        auto e = host_event("unsubclass", false);
        e.add("why", "the window's procedure is no longer ours");
        events().write(std::move(e));
        return false;
    }
    SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig_wndproc));
    return true;
}

}  // namespace poe2::overlay
