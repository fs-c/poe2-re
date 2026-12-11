#pragma once

// What poe2-load and the overlay DLL (poe2-inproc) share: the IPC slot, the
// status, and the lifecycle the loader drives.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace poe2::overlay {

// Each DLL's slot, named after its file (two are loaded during a reload), in
// the game's session. The loader (elevated, on the same desktop) copies its
// DLL's to kStatusName, which an SSH session can see too.
inline constexpr wchar_t kIpcPrefix[] = L"Local\\poe2-inproc-slot-";
inline constexpr wchar_t kStatusName[] = L"Global\\poe2-re-status";

// How long the DLL goes on trying to prepare; the loader waits for it that
// long and kPrepareSlackMs more (the attempt under way).
inline constexpr DWORD kPrepareMs = 20000;
inline constexpr DWORD kPrepareSlackMs = 5000;

// How far the overlay has come, for `poe2-load --status`.
enum class Status : LONG {
    None = 0,
    Installing,  // loaded, preparing
    Prepared,    // what to hook is found; hooks once started (IpcSlot::start)
    Hooked,      // hooks in: waiting for the game to present a frame
    Drawing,     // ImGui is up on the game's swapchain and drew a frame
    Failed,      // gave up (see note)
};

[[nodiscard]] inline const char* status_name(Status s) {
    switch (s) {
        case Status::None:
            return "none";
        case Status::Installing:
            return "installing";
        case Status::Prepared:
            return "prepared";
        case Status::Hooked:
            return "hooked";
        case Status::Drawing:
            return "drawing";
        case Status::Failed:
            return "failed";
    }
    return "?";
}

// Shared with poe2-load: written by the DLL, read by the loader.
struct IpcSlot {
    HMODULE module = nullptr;
    LPTHREAD_START_ROUTINE unload = nullptr;
    LPTHREAD_START_ROUTINE start = nullptr;
    LPTHREAD_START_ROUTINE capture = nullptr;  // poe2_inproc_capture
    volatile LONG status = 0;  // Status
    volatile LONG faults = 0;  // faults caught in the overlay's own code
    char build[96]{};          // kBuildId
    char file[MAX_PATH]{};     // the DLL's file name
    char note[256]{};          // the last fault or failure
};

// The overlay comes up in two steps, so that a reload switches over in one
// short step: prepare finds what to hook while an older overlay still runs;
// start, once that one has taken its hooks out, opens the event log and
// hooks. A start that fails takes out what it set up (and reports Failed).
bool prepare_overlay();
bool start_overlay();
// Takes the hooks out of the game's way, waits for every thread in one of
// them to leave, then takes the rest down. False (reported Failed) when the
// DLL must stay loaded: a thread stayed in a hook, or the game window's
// procedure is no longer ours. Idempotent.
bool uninstall_overlay();

// Into the IpcSlot. `note` (may be null) replaces the note. Failed is final:
// a later report of another status is dropped, note and all.
void report(Status status, const char* note = nullptr);
// A fault was caught in the overlay's own code: counted, and `note` kept.
void report_fault(const char* note);
// This DLL's slot (what the loader sees), null when it could not be mapped.
[[nodiscard]] const IpcSlot* slot();

}  // namespace poe2::overlay
