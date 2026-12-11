// clang-format off
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
// clang-format on

#include "host/overlay.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

namespace {

using poe2::overlay::IpcSlot;
using poe2::overlay::Status;

// PoE 1 and 2 ship executables of the same names (PathOfExileSteam.exe for
// Steam, PathOfExile.exe standalone): the game is the one installed in a
// "Path of Exile 2" directory.
constexpr const wchar_t* kGameExes[] = {L"PathOfExileSteam.exe", L"PathOfExile.exe"};
constexpr wchar_t kGameDir[] = L"\\Path of Exile 2\\";

// One loader at a time: the running one holds kRunning and unloads when
// kStop is set (by Ctrl+C, or by a newer loader taking over). Once its
// overlay has taken its hooks out it sets kReleased, before it frees the DLL,
// so that the newer one can start its own right away.
constexpr wchar_t kStop[] = L"Global\\poe2-re-load-stop";
constexpr wchar_t kRunning[] = L"Global\\poe2-re-load-running";
constexpr wchar_t kReleased[] = L"Global\\poe2-re-load-released";
// --capture asks the running loader (kCapture), which runs the overlay's
// capture in the game and answers (kCaptured) with its code in the mirror.
constexpr wchar_t kCapture[] = L"Global\\poe2-re-capture";
constexpr wchar_t kCaptured[] = L"Global\\poe2-re-captured";
// The capture in the game, and the answer to --capture.
constexpr DWORD kCaptureMs = 60000;
constexpr DWORD kCaptureAnswerMs = kCaptureMs + 10000;

// How often the status is copied to kStatusName.
constexpr DWORD kMirrorMs = 100;
// A loader that failed shows why this long (its console, and --status).
constexpr DWORD kFailedShowMs = 30000;
// The overlay's unload: up to 5 s for the threads in its hooks to leave, up
// to 30 s for a prepare in progress, and the scanner thread's last scan.
constexpr DWORD kUnloadMs = 45000;

// kStatusName: the newest loader's (`loader`) DLL slot, or its own failure.
struct Mirror {
    DWORD loader = 0;
    IpcSlot slot;
    // The last capture's code (poe2_inproc_capture; 2 when it did not run).
    volatile LONG capture_code = -1;
};

HANDLE g_stop = nullptr;

BOOL WINAPI on_ctrl(DWORD) {
    if (g_stop != nullptr) {
        SetEvent(g_stop);
    }
    return TRUE;
}

// The image path of process `pid`, empty when it cannot be queried.
std::wstring image_path(std::uint32_t pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == nullptr) {
        return {};
    }
    wchar_t path[MAX_PATH * 2]{};
    DWORD n = MAX_PATH * 2;
    const bool ok = QueryFullProcessImageNameW(process, 0, path, &n) != FALSE;
    CloseHandle(process);
    return ok ? std::wstring(path, n) : std::wstring();
}

// The running PoE 2 client, 0 when there is none.
std::uint32_t find_game_pid() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return 0;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    std::uint32_t pid = 0;
    for (BOOL ok = Process32FirstW(snap, &entry); ok && pid == 0;
         ok = Process32NextW(snap, &entry)) {
        for (const wchar_t* exe : kGameExes) {
            if (_wcsicmp(entry.szExeFile, exe) == 0 &&
                image_path(entry.th32ProcessID).find(kGameDir) != std::wstring::npos) {
                pid = entry.th32ProcessID;
            }
        }
    }
    CloseHandle(snap);
    return pid;
}

// The DLL beside this loader, of the same build: poe2-load<suffix>.exe loads
// poe2-inproc<suffix>.dll (tools/deploy.sh names both poe2-*-<hash>).
std::wstring dll_path() {
    wchar_t self[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return {};
    }
    const std::wstring path(self, n);
    const auto slash = path.find_last_of(L"\\/");
    const std::wstring dir = slash == std::wstring::npos ? L"" : path.substr(0, slash + 1);
    const std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    constexpr std::wstring_view kLoad = L"poe2-load";
    constexpr std::wstring_view kExe = L".exe";
    if (name.size() < kLoad.size() + kExe.size() ||
        _wcsnicmp(name.c_str(), kLoad.data(), kLoad.size()) != 0) {
        return {};
    }
    const std::wstring suffix =
        name.substr(kLoad.size(), name.size() - kLoad.size() - kExe.size());
    return dir + L"poe2-inproc" + suffix + L".dll";
}

std::wstring file_name(const std::wstring& path) {
    const auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

// The overlay DLLs in the game: `ours`, and any other poe2-inproc*.dll.
struct Loaded {
    bool ours = false;
    bool other = false;
};

// Empty (said why) when the game's module list cannot be read.
std::optional<Loaded> overlays_loaded(std::uint32_t pid, const std::wstring& ours) {
    HANDLE snap = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 10 && snap == INVALID_HANDLE_VALUE; ++i) {
        snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (snap == INVALID_HANDLE_VALUE && GetLastError() != ERROR_BAD_LENGTH) {
            break;
        }
    }
    if (snap == INVALID_HANDLE_VALUE) {
        std::fprintf(stderr, "the game's module list could not be read (%lu)\n", GetLastError());
        return std::nullopt;
    }
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    Loaded out;
    for (BOOL ok = Module32FirstW(snap, &entry); ok; ok = Module32NextW(snap, &entry)) {
        if (_wcsicmp(entry.szModule, ours.c_str()) == 0) {
            out.ours = true;
        } else if (_wcsnicmp(entry.szModule, L"poe2-inproc", 11) == 0) {
            out.other = true;
        }
    }
    CloseHandle(snap);
    return out;
}

// A click in a console with QuickEdit selects text and stops the program at
// its next output.
void no_quick_edit() {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (in != INVALID_HANDLE_VALUE && GetConsoleMode(in, &mode)) {
        SetConsoleMode(in, (mode & ~ENABLE_QUICK_EDIT_MODE) | ENABLE_EXTENDED_FLAGS);
    }
}

LPTHREAD_START_ROUTINE kernel_proc(const char* name) {
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    const FARPROC addr = kernel != nullptr ? GetProcAddress(kernel, name) : nullptr;
    LPTHREAD_START_ROUTINE fn = nullptr;
    static_assert(sizeof(fn) == sizeof(addr));
    std::memcpy(&fn, &addr, sizeof(fn));
    return fn;
}

// Runs `fn(arg)` in the game; its exit code in `code`.
bool remote_thread(HANDLE process, LPTHREAD_START_ROUTINE fn, void* arg, DWORD timeout_ms,
                   DWORD* code = nullptr) {
    HANDLE thread = CreateRemoteThread(process, nullptr, 0, fn, arg, 0, nullptr);
    if (thread == nullptr) {
        std::fprintf(stderr, "CreateRemoteThread failed (%lu)\n", GetLastError());
        return false;
    }
    const DWORD wait = WaitForSingleObject(thread, timeout_ms);
    if (code != nullptr) {
        GetExitCodeThread(thread, code);
    }
    CloseHandle(thread);
    return wait == WAIT_OBJECT_0;
}

// A read-only view of a named mapping the size of an IpcSlot, or null.
const IpcSlot* open_view(const std::wstring& name, HANDLE* map) {
    *map = OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str());
    if (*map == nullptr) {
        return nullptr;
    }
    const auto* view =
        static_cast<const IpcSlot*>(MapViewOfFile(*map, FILE_MAP_READ, 0, 0, sizeof(IpcSlot)));
    if (view == nullptr) {
        CloseHandle(*map);
        *map = nullptr;
    }
    return view;
}

double ms_since(LARGE_INTEGER from) {
    LARGE_INTEGER now{};
    LARGE_INTEGER freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    return static_cast<double>(now.QuadPart - from.QuadPart) * 1000.0 /
           static_cast<double>(freq.QuadPart);
}

LARGE_INTEGER clock_now() {
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return t;
}

// --status: the overlay in the game, one line. Exit code 0 when it draws, 1
// when it failed, 2 while on its way, 3 when there is none.
int status() {
    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, poe2::overlay::kStatusName);
    const auto* view = map != nullptr ? static_cast<const Mirror*>(MapViewOfFile(
                                            map, FILE_MAP_READ, 0, 0, sizeof(Mirror)))
                                      : nullptr;
    if (view == nullptr) {
        if (map != nullptr) {
            CloseHandle(map);
        }
        std::printf("status=none\n");
        return 3;
    }
    const IpcSlot slot = view->slot;
    UnmapViewOfFile(view);
    CloseHandle(map);
    const auto s = static_cast<Status>(slot.status);
    std::printf("status=%s file=%s build=\"%s\" faults=%ld note=\"%s\"\n",
                poe2::overlay::status_name(s), slot.file, slot.build, slot.faults, slot.note);
    return s == Status::Drawing ? 0 : s == Status::Failed ? 1 : 2;
}

class Loader {
   public:
    ~Loader() {
        if (view_ != nullptr) {
            UnmapViewOfFile(view_);
        }
        if (mirror_ != nullptr) {
            UnmapViewOfFile(mirror_);
        }
        for (HANDLE h :
             {slot_map_, mirror_map_, released_, running_, process_, capture_, captured_}) {
            if (h != nullptr) {
                CloseHandle(h);
            }
        }
    }

    // kStatusName, claimed: older loaders stop writing it.
    void claim_mirror(const std::wstring& dll) {
        mirror_map_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                         sizeof(Mirror), poe2::overlay::kStatusName);
        mirror_ = mirror_map_ != nullptr ? static_cast<Mirror*>(MapViewOfFile(
                                               mirror_map_, FILE_MAP_WRITE, 0, 0, sizeof(Mirror)))
                                         : nullptr;
        if (mirror_ == nullptr) {
            std::fprintf(stderr, "status mirror failed (%lu)\n", GetLastError());
            return;
        }
        IpcSlot own{};
        own.status = static_cast<LONG>(Status::Installing);
        WideCharToMultiByte(CP_UTF8, 0, file_name(dll).c_str(), -1, own.file, sizeof(own.file),
                            nullptr, nullptr);
        std::snprintf(own.note, sizeof(own.note), "loading");
        mirror_->slot = own;
        InterlockedExchange(reinterpret_cast<volatile LONG*>(&mirror_->loader),
                            static_cast<LONG>(GetCurrentProcessId()));
    }

    // The DLL's slot to kStatusName, while this loader is the newest.
    void mirror() {
        if (mirror_ != nullptr && view_ != nullptr && mirror_->loader == GetCurrentProcessId()) {
            mirror_->slot = *view_;
        }
    }

    // Says why in the console and in kStatusName for a while, then 1.
    int fail(const char* why) {
        std::printf("FAILED: %s\n", why);
        if (mirror_ != nullptr && mirror_->loader == GetCurrentProcessId()) {
            std::snprintf(mirror_->slot.note, sizeof(mirror_->slot.note), "%s", why);
            InterlockedExchange(&mirror_->slot.status, static_cast<LONG>(Status::Failed));
        }
        Sleep(kFailedShowMs);
        return 1;
    }

    bool events() {
        g_stop = CreateEventW(nullptr, TRUE, FALSE, kStop);
        released_ = CreateEventW(nullptr, TRUE, FALSE, kReleased);
        running_ = CreateMutexW(nullptr, FALSE, kRunning);
        capture_ = CreateEventW(nullptr, FALSE, FALSE, kCapture);
        captured_ = CreateEventW(nullptr, FALSE, FALSE, kCaptured);
        if (g_stop == nullptr || released_ == nullptr || running_ == nullptr ||
            capture_ == nullptr || captured_ == nullptr) {
            std::fprintf(stderr, "loader events failed (%lu)\n", GetLastError());
            return false;
        }
        return true;
    }

    // Stops the running loader, as soon as its overlay is out of the game's
    // way (kReleased; it is still freeing the DLL then), or it has gone.
    bool take_over() {
        ResetEvent(released_);
        SetEvent(g_stop);
        HANDLE wait[2] = {running_, released_};
        const DWORD which = WaitForMultipleObjects(2, wait, FALSE, kUnloadMs + 15000);
        // Seen by the old loader by now (it released, or it is gone).
        ResetEvent(g_stop);
        if (which == WAIT_OBJECT_0 || which == WAIT_ABANDONED_0) {
            owned_ = true;
        } else if (which == WAIT_OBJECT_0 + 1) {
            released_ok_ = true;
        } else {
            std::fprintf(stderr, "the running loader did not stop\n");
            return false;
        }
        return true;
    }

    // --capture: asks the running loader for a capture, and waits for its
    // answer. Exit code 0 when every check held, 1 when some did not, 2 when
    // nothing was read or no loader answered.
    int request_capture() {
        ResetEvent(captured_);
        SetEvent(capture_);
        if (WaitForSingleObject(captured_, kCaptureAnswerMs) != WAIT_OBJECT_0) {
            ResetEvent(capture_);
            std::printf("capture: no running loader answered\n");
            return 2;
        }
        HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, poe2::overlay::kStatusName);
        const auto* view = map != nullptr ? static_cast<const Mirror*>(MapViewOfFile(
                                                map, FILE_MAP_READ, 0, 0, sizeof(Mirror)))
                                          : nullptr;
        const LONG code = view != nullptr ? view->capture_code : 2;
        if (view != nullptr) {
            UnmapViewOfFile(view);
        }
        if (map != nullptr) {
            CloseHandle(map);
        }
        std::printf("capture: %s\n", code == 0   ? "every check held"
                                      : code == 1 ? "some checks failed"
                                                  : "nothing was read (see the event log)");
        return code == 0 || code == 1 ? static_cast<int>(code) : 2;
    }

    // The mutex, once the old loader has gone.
    void own() {
        if (owned_) {
            return;
        }
        const DWORD wait = WaitForSingleObject(running_, 30000);
        owned_ = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
        if (!owned_) {
            std::fprintf(stderr, "the old loader did not exit\n");
        }
    }

    int load(std::uint32_t pid, const std::wstring& path) {
        // A switch only from an overlay that is there: a loader whose game
        // is gone (or that hangs) has nothing to hand over.
        const auto loaded_now = overlays_loaded(pid, file_name(path));
        if (!loaded_now) {
            return fail("the game's module list could not be read");
        }
        if (loaded_now->ours) {
            std::printf("this build already runs in the game\n");
            return 0;
        }
        const bool handover = loaded_now->other;
        claim_mirror(path);
        process_ = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                   PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ |
                                   SYNCHRONIZE,
                               FALSE, pid);
        if (process_ == nullptr) {
            return fail("OpenProcess failed");
        }
        const auto load_library = kernel_proc("LoadLibraryW");
        free_library_ = kernel_proc("FreeLibrary");
        if (load_library == nullptr || free_library_ == nullptr) {
            return fail("kernel32 LoadLibraryW/FreeLibrary missing");
        }
        // Loaded and prepared beside the running overlay.
        const auto t0 = clock_now();
        const std::size_t bytes = (path.size() + 1) * sizeof(wchar_t);
        void* remote =
            VirtualAllocEx(process_, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        SIZE_T written = 0;
        if (remote == nullptr ||
            !WriteProcessMemory(process_, remote, path.c_str(), bytes, &written) ||
            written != bytes) {
            return fail("writing the DLL's path into the game failed");
        }
        const bool loaded = remote_thread(process_, load_library, remote, 15000);
        VirtualFreeEx(process_, remote, 0, MEM_RELEASE);
        view_ = loaded ? open_view(poe2::overlay::kIpcPrefix + file_name(path), &slot_map_)
                       : nullptr;
        if (view_ == nullptr) {
            return fail("the DLL did not load");
        }
        Status s = Status::Installing;
        constexpr DWORD kPollMs = 5;
        for (DWORD i = 0; i < (poe2::overlay::kPrepareMs + poe2::overlay::kPrepareSlackMs) / kPollMs;
             ++i) {
            mirror();
            s = static_cast<Status>(view_->status);
            if (s != Status::Installing) {
                break;
            }
            Sleep(kPollMs);
        }
        mirror();
        if (s != Status::Prepared) {
            char why[320];
            std::snprintf(why, sizeof(why), "not prepared (%s): %s", poe2::overlay::status_name(s),
                          view_->note);
            unload_dll();
            return fail(why);
        }
        std::printf("loaded and prepared in %.0f ms\n", ms_since(t0));

        // The switch: the old overlay out, this one in.
        const auto t1 = clock_now();
        if (handover && !take_over()) {
            unload_dll();
            return fail("the running loader did not hand over (the old overlay stays)");
        }
        if (handover && !released_ok_) {
            // Its loader went (the mutex is ours): did it unload its overlay?
            const auto after = overlays_loaded(pid, file_name(path));
            if (!after || after->other) {
                unload_dll();
                return fail(!after ? "the game's module list could not be read"
                                   : "the old overlay is still loaded (its loader exited "
                                     "without unloading it)");
            }
        }
        const double out_ms = ms_since(t1);
        DWORD started = 1;
        if (!remote_thread(process_, view_->start, nullptr, 10000, &started)) {
            // Still starting, or hung: its state is not known, so it stays.
            return fail("start did not finish (the DLL stays loaded)");
        }
        mirror();
        std::printf("switched in %.0f ms (the old one out in %.0f ms)\n", ms_since(t1), out_ms);
        if (started != 0) {
            char why[320];
            std::snprintf(why, sizeof(why), "start failed: %s", view_->note);
            unload_dll();
            return fail(why);
        }
        if (handover) {
            own();
        } else {
            // A stale loader may hold the mutex: this one is the loader now
            // all the same (it answers kStop).
            owned_ = WaitForSingleObject(running_, 0) == WAIT_OBJECT_0;
        }
        return run();
    }

   private:
    // Until stopped or the game exits; the status mirrored meanwhile.
    int run() {
        std::printf("Ctrl+C or close this window to unload.\n");
        SetConsoleCtrlHandler(on_ctrl, TRUE);
        HANDLE wait[3] = {g_stop, process_, capture_};
        DWORD which = WAIT_TIMEOUT;
        while (which == WAIT_TIMEOUT || which == WAIT_OBJECT_0 + 2) {
            if (which == WAIT_OBJECT_0 + 2) {
                capture();
            }
            mirror();
            which = WaitForMultipleObjects(3, wait, FALSE, kMirrorMs);
        }
        if (which == WAIT_OBJECT_0 + 1) {
            std::printf("game exited\n");
            return 0;
        }
        std::printf("unloading...\n");
        if (!unload_dll()) {
            // The newer loader (if any) finds the old overlay still loaded
            // once this one has gone, and does not start its own.
            mirror();
            std::printf("FAILED: unload: %s\n", view_->note);
            return 1;
        }
        std::printf("unloaded\n");
        return 0;
    }

    // The overlay's capture in the game; its code to the mirror, kCaptured set.
    void capture() {
        DWORD code = 2;
        if (!remote_thread(process_, view_->capture, nullptr, kCaptureMs, &code)) {
            std::printf("capture did not finish\n");
            code = 2;
        }
        std::printf("capture: code %lu\n", code);
        if (mirror_ != nullptr && mirror_->loader == GetCurrentProcessId()) {
            InterlockedExchange(&mirror_->capture_code, static_cast<LONG>(code));
        }
        SetEvent(captured_);
    }

    // The overlay unloaded (poe2_inproc_unload), kReleased set, and the DLL
    // freed; only when the unload said it may go. False (said why) when it
    // stays loaded.
    bool unload_dll() {
        const HMODULE module = view_->module;
        DWORD code = 1;
        if (!remote_thread(process_, view_->unload, nullptr, kUnloadMs, &code)) {
            std::printf("unload did not finish: the DLL stays loaded\n");
            return false;
        }
        if (code != 0) {
            std::printf("unload failed (%s): the DLL stays loaded\n", view_->note);
            return false;
        }
        SetEvent(released_);
        if (!remote_thread(process_, free_library_, module, 10000)) {
            std::printf("FreeLibrary did not finish\n");
            return false;
        }
        return true;
    }

    HANDLE process_ = nullptr;
    HANDLE running_ = nullptr;
    HANDLE released_ = nullptr;
    HANDLE capture_ = nullptr;
    HANDLE captured_ = nullptr;
    HANDLE slot_map_ = nullptr;
    HANDLE mirror_map_ = nullptr;
    const IpcSlot* view_ = nullptr;
    Mirror* mirror_ = nullptr;
    LPTHREAD_START_ROUTINE free_library_ = nullptr;
    bool owned_ = false;
    // take_over: the old loader said its overlay is out (kReleased).
    bool released_ok_ = false;
};

}  // namespace

// poe2-load [--unload | --status | --capture]: loads its poe2-inproc DLL into
// the game and switches over to it from the loader already running, if any;
// --unload only stops that one; --status says how the overlay in the game is
// doing; --capture has it write a capture to its event log.
int wmain(int argc, wchar_t** argv) {
    const wchar_t* arg = argc > 1 ? argv[1] : L"";
    if (argc > 2 || (argc > 1 && std::wcscmp(arg, L"--status") != 0 &&
                     std::wcscmp(arg, L"--unload") != 0 && std::wcscmp(arg, L"--capture") != 0)) {
        std::fprintf(stderr, "usage: poe2-load [--unload | --status | --capture]\n");
        return 2;
    }
    if (std::wcscmp(arg, L"--status") == 0) {
        return status();
    }
    no_quick_edit();
    Loader loader;
    if (!loader.events()) {
        return 1;
    }
    if (std::wcscmp(arg, L"--unload") == 0) {
        return loader.take_over() ? 0 : 1;
    }
    if (std::wcscmp(arg, L"--capture") == 0) {
        return loader.request_capture();
    }
    const auto path = dll_path();
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::fwprintf(stderr, L"missing %s\n", path.c_str());
        return 1;
    }
    const std::uint32_t pid = find_game_pid();
    if (pid == 0) {
        std::fprintf(stderr, "Path of Exile 2 is not running\n");
        return 1;
    }
    std::fwprintf(stdout, L"pid %u\n%s\n", pid, path.c_str());
    return loader.load(pid, path);
}
