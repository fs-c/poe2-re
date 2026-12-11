#include "build_id.hpp"
#include "game/capture.hpp"
#include "host/crash.hpp"
#include "host/overlay.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace {

HANDLE g_ipc = nullptr;
poe2::overlay::IpcSlot* g_slot = nullptr;

// The thread that prepares the overlay, and the unload asking it to stop.
HANDLE g_boot = nullptr;
std::atomic<bool> g_boot_stop{false};
constexpr DWORD kPrepareRetryMs = 200;
// How long unload waits for a prepare in progress to end.
constexpr DWORD kBootWaitMs = poe2::overlay::kPrepareMs + poe2::overlay::kPrepareSlackMs;

int guarded_seh(bool (*step)(), DWORD* code) {
    __try {
        return step() ? 1 : 0;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// A fault in preparing or starting fails the overlay rather than the game:
// 0 for false, 1 for true, -1 for a fault (its code in `code`). A probe
// (host/crash.hpp): the fault is reported here, not recorded as a crash.
int guarded(bool (*step)(), DWORD* code) {
    poe2::crash_probe_enter();
    const int r = guarded_seh(step, code);
    poe2::crash_probe_leave();
    return r;
}

bool failed_on_fault(int result, DWORD code, const char* step) {
    if (result >= 0) {
        return false;
    }
    char note[96];
    std::snprintf(note, sizeof(note), "%s raised 0x%08lX", step, code);
    poe2::overlay::report(poe2::overlay::Status::Failed, note);
    return true;
}

DWORD WINAPI boot(LPVOID) {
    const ULONGLONG until = GetTickCount64() + poe2::overlay::kPrepareMs;
    while (GetTickCount64() < until) {
        if (g_boot_stop.load()) {
            return 1;
        }
        DWORD code = 0;
        const int r = guarded(&poe2::overlay::prepare_overlay, &code);
        if (failed_on_fault(r, code, "prepare")) {
            return 1;
        }
        if (r == 1) {
            return 0;
        }
        Sleep(kPrepareRetryMs);
    }
    poe2::overlay::report(poe2::overlay::Status::Failed, "overlay prepare gave up");
    return 1;
}

void copy_text(char* to, std::size_t size, const char* text) {
    std::snprintf(to, size, "%s", text);
}

}  // namespace

namespace poe2::overlay {

void report(Status status, const char* note) {
    if (g_slot == nullptr) {
        return;
    }
    if (status != Status::Failed &&
        InterlockedCompareExchange(&g_slot->status, 0, 0) == static_cast<LONG>(Status::Failed)) {
        return;
    }
    if (note != nullptr) {
        copy_text(g_slot->note, sizeof(g_slot->note), note);
    }
    MemoryBarrier();
    InterlockedExchange(&g_slot->status, static_cast<LONG>(status));
}

const IpcSlot* slot() {
    return g_slot;
}

void report_fault(const char* note) {
    if (g_slot == nullptr) {
        return;
    }
    copy_text(g_slot->note, sizeof(g_slot->note), note);
    MemoryBarrier();
    InterlockedIncrement(&g_slot->faults);
}

}  // namespace poe2::overlay

extern "C" __declspec(dllexport) DWORD WINAPI poe2_inproc_start(LPVOID) {
    DWORD code = 0;
    const int r = guarded(&poe2::overlay::start_overlay, &code);
    if (failed_on_fault(r, code, "start")) {
        // Whatever it had set up comes out with the unload.
        return 1;
    }
    return r == 1 ? 0 : 1;
}

// 0 once the DLL may be freed; 1 (reported Failed) when it must stay.
extern "C" __declspec(dllexport) DWORD WINAPI poe2_inproc_unload(LPVOID) {
    g_boot_stop.store(true);
    if (g_boot != nullptr) {
        if (WaitForSingleObject(g_boot, kBootWaitMs) != WAIT_OBJECT_0) {
            poe2::overlay::report(poe2::overlay::Status::Failed,
                                 "unload: the overlay is still preparing: the DLL stays loaded");
            return 1;
        }
        CloseHandle(g_boot);
        g_boot = nullptr;
    }
    return poe2::overlay::uninstall_overlay() ? 0 : 1;
}

namespace {

int capture_seh(int* failed, DWORD* code) {
    __try {
        *failed = poe2::game::capture();
        return 1;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

}  // namespace

// One capture (game/capture.hpp) into the event log: 0 when every check held,
// 1 when some did not, 2 when nothing was read (the overlay is not up, the
// game is another build, or the capture faulted outside its guarded reads).
extern "C" __declspec(dllexport) DWORD WINAPI poe2_inproc_capture(LPVOID) {
    const auto status = static_cast<poe2::overlay::Status>(g_slot != nullptr ? g_slot->status : 0);
    if (status != poe2::overlay::Status::Hooked && status != poe2::overlay::Status::Drawing) {
        return 2;
    }
    int failed = 0;
    DWORD code = 0;
    poe2::crash_probe_enter();
    const int r = capture_seh(&failed, &code);
    poe2::crash_probe_leave();
    if (r < 0) {
        char note[96];
        std::snprintf(note, sizeof(note), "capture raised 0x%08lX", code);
        poe2::overlay::report_fault(note);
        return 2;
    }
    return failed < 0 ? 2 : failed > 0 ? 1 : 0;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        poe2::crash_install(instance);
        wchar_t path[MAX_PATH]{};
        const DWORD n = GetModuleFileNameW(instance, path, MAX_PATH);
        const wchar_t* file = path;
        for (DWORD i = 0; i < n; ++i) {
            if (path[i] == L'\\' || path[i] == L'/') {
                file = path + i + 1;
            }
        }
        const std::wstring name = std::wstring(poe2::overlay::kIpcPrefix) + file;
        g_ipc = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                   sizeof(poe2::overlay::IpcSlot), name.c_str());
        if (g_ipc != nullptr) {
            g_slot = static_cast<poe2::overlay::IpcSlot*>(
                MapViewOfFile(g_ipc, FILE_MAP_WRITE, 0, 0, sizeof(poe2::overlay::IpcSlot)));
            if (g_slot != nullptr) {
                g_slot->module = instance;
                g_slot->unload = &poe2_inproc_unload;
                g_slot->start = &poe2_inproc_start;
                g_slot->capture = &poe2_inproc_capture;
                copy_text(g_slot->build, sizeof(g_slot->build), poe2::kBuildId);
                WideCharToMultiByte(CP_UTF8, 0, file, -1, g_slot->file, sizeof(g_slot->file),
                                    nullptr, nullptr);
                g_slot->status = static_cast<LONG>(poe2::overlay::Status::Installing);
            }
        }
        g_boot = CreateThread(nullptr, 0, &boot, nullptr, 0, nullptr);
        if (g_boot == nullptr) {
            poe2::overlay::report(poe2::overlay::Status::Failed, "the prepare thread did not start");
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved != nullptr) {
            // The process is going down, its other threads gone: nothing is
            // waited for, and nothing needs taking out.
            return TRUE;
        }
        // FreeLibrary: the loader has unloaded the overlay already
        // (poe2_inproc_unload returned 0), so this finds nothing to do.
        poe2::overlay::uninstall_overlay();
        if (g_boot != nullptr) {
            CloseHandle(g_boot);
            g_boot = nullptr;
        }
        if (g_slot != nullptr) {
            UnmapViewOfFile(g_slot);
            g_slot = nullptr;
        }
        if (g_ipc != nullptr) {
            CloseHandle(g_ipc);
            g_ipc = nullptr;
        }
        poe2::crash_uninstall();
    }
    return TRUE;
}
