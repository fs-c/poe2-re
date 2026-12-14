#include "game/ui_controls.hpp"

#include "game/memory.hpp"
#include "game/offsets.hpp"
#include "game/pattern.hpp"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>

namespace poe2::game::ui {
namespace {

using std::uintptr_t;
namespace o = off;

template <typename T>
T& at(uintptr_t base, std::uint32_t off) {
    return *reinterpret_cast<T*>(base + off);
}

// An MSVC std::wstring as the game lays it out. One the overlay passes by
// const reference borrows its characters (capacity over 7: a pointer); one
// the game takes over is filled with wstring_assign (the game's
// allocator).
struct GameWString {
    union {
        wchar_t buf[8];
        const wchar_t* ptr;
    };
    std::size_t size;
    std::size_t capacity;
};
static_assert(sizeof(GameWString) == 32);

GameWString borrow(const std::wstring& s) {
    GameWString w{};
    w.ptr = s.c_str();
    w.size = s.size();
    w.capacity = s.size() < 8 ? 8 : s.size();
    return w;
}

struct PathView {
    const wchar_t* data;
    std::size_t size;
};

// A shared_ptr<signal> as the event getters give it (MSVC: uses at +8 of
// the control block, weak references at +12).
struct SharedSignal {
    uintptr_t signal;
    uintptr_t control_block;
};

using CreateFn = uintptr_t (*)(void* parser, uintptr_t manager, const GameWString* type);
using LoadUiFn = void (*)(uintptr_t control, const GameWString* path);
using FindFn = uintptr_t (*)(uintptr_t children, const PathView* path);
using InsertFn = void (*)(uintptr_t children, std::size_t index, uintptr_t child);
using RemoveAtFn = uintptr_t (*)(uintptr_t children, std::size_t index);
using DestroyFn = void (*)(uintptr_t control);
using SetVisibleFn = void (*)(uintptr_t control, bool visible);
using AssignFn = GameWString* (*)(GameWString* s, const wchar_t* chars, std::size_t n);
using GetSignalFn = SharedSignal* (*)(uintptr_t event, SharedSignal* out, bool create);
using GrowFn = void (*)(uintptr_t signal);
using EntrySizeFn = std::size_t (*)(uintptr_t entry);
using SetTextFn = void (*)(uintptr_t iface, GameWString* text);
using SetCheckedFn = void (*)(uintptr_t check_box, bool checked, bool notify);
using CtrlFn = void (*)(uintptr_t control_block);
using SetSizeFn = void (*)(uintptr_t control, float width, float height);
using ItemIfaceFn = uintptr_t (*)(uintptr_t control);
using AddItemFn = std::size_t (*)(uintptr_t iface, GameWString* text, void* data, bool enabled,
                                  int extra);
using GetOptionalFn = void* (*)(uintptr_t iface, void* out);
using CreateSliderFn = uintptr_t (*)(uintptr_t children);
using SliderSetValueFn = void (*)(uintptr_t iface, int value, bool notify, bool force);
using SliderSetRangeFn = void (*)(uintptr_t iface, int min, int max);
using UpdateFn = void (*)(uintptr_t control);
using AddTabFn = std::size_t (*)(uintptr_t tabs, GameWString* title, std::uint32_t colour,
                                 uintptr_t unused, const void* icon, bool alt_style);
using GetPageFn = uintptr_t (*)(uintptr_t iface, std::size_t index);
using SetCollapsedFn = void (*)(uintptr_t frame, bool collapsed);

// std::optional<size_t> as MSVC lays it out.
struct GameOptionalIndex {
    std::size_t value;
    bool has_value;
};

template <typename Fn>
Fn fn(uintptr_t address) {
    return reinterpret_cast<Fn>(address);
}

template <typename Fn>
Fn vslot(uintptr_t object, std::uint32_t slot) {
    return reinterpret_cast<Fn>(at<uintptr_t*>(object, 0)[slot]);
}

void release(const SharedSignal& sp) {
    const uintptr_t c = sp.control_block;
    if (c == 0) {
        return;
    }
    auto* uses = reinterpret_cast<volatile long*>(c + 8);
    auto* weaks = reinterpret_cast<volatile long*>(c + 12);
    if (_InterlockedDecrement(uses) == 0) {
        vslot<CtrlFn>(c, 0)(c);  // _Destroy
        if (_InterlockedDecrement(weaks) == 0) {
            vslot<CtrlFn>(c, 1)(c);  // _Delete_this
        }
    }
}

// ---- Delegates --------------------------------------------------------------

// An entry: {vtable, id, unused}.
constexpr std::size_t kEntrySize = 24;

// The page: code (read and execute) then data (read and write): the
// dispatch at kDispatch, the entries' vtable at kVtable.
constexpr std::size_t kPage = 0x1000;
constexpr std::size_t kDispatch = kPage;
constexpr std::size_t kVtable = kPage + 0x10;
// The code's functions, each at its offset in the page.
constexpr std::size_t kDestroy = 0x00;
constexpr std::size_t kSize = 0x10;
constexpr std::size_t kKind = 0x20;
constexpr std::size_t kInvoke = 0x30;
constexpr std::size_t kClone = 0x50;
constexpr std::size_t kNothing = 0x70;

uintptr_t g_page = 0;

// A string the game takes over (and frees): its characters allocated by it.
GameWString game_string(const ControlSites& s, std::wstring_view text) {
    GameWString w{};
    w.capacity = 7;
    fn<AssignFn>(s.wstring_assign)(&w, text.data(), text.size());
    return w;
}

void put(std::size_t at_off, std::initializer_list<std::uint8_t> code) {
    std::memcpy(reinterpret_cast<void*>(g_page + at_off), code.begin(), code.size());
}

}  // namespace

const ControlSites* control_sites(std::string* why) {
    static std::optional<ControlSites> found;
    static std::mutex m;
    std::lock_guard lock(m);
    if (found) {
        return &*found;
    }
    ControlSites s;
    bool ok = true;
    const auto entry = [&](std::string_view aob, const char* name, uintptr_t* out) {
        std::string w;
        const auto at_ = find_unique(aob, &w);
        if (!at_) {
            *why += std::string(name) + ": " + w + "; ";
            ok = false;
            return;
        }
        *out = *at_;
    };
    const auto call = [&](std::string_view aob, std::uint32_t call_at, const char* name,
                          uintptr_t* out) {
        std::string w;
        const auto site = find_unique(aob, &w);
        const auto target = site ? rip_target(*site + call_at, o::kCallDisp, o::kCallLen)
                                 : std::nullopt;
        if (!target) {
            *why += std::string(name) + "'s call: " + (site ? "unreadable" : w) + "; ";
            ok = false;
            return;
        }
        *out = *target;
    };
    entry(o::kCreateControlByTypeNameAob, "create_control_by_type_name", &s.create_by_type_name);
    entry(o::kLoadUiFileAob, "load_ui_file", &s.load_ui_file);
    entry(o::kFindChildByPathAob, "find_child_by_path", &s.find_child_by_path);
    entry(o::kInsertChildAob, "insert_child", &s.insert_child);
    entry(o::kRemoveChildAtAob, "remove_child_at", &s.remove_child_at);
    entry(o::kDestroyControlAob, "destroy_control", &s.destroy_control);
    entry(o::kSetVisibleAob, "set_visible", &s.set_visible);
    entry(o::kWstringAssignAob, "wstring_assign", &s.wstring_assign);
    call(o::kEventSignalASiteAob, o::kEventSignalASiteCall, "event_get_signal_a", &s.get_signal_a);
    call(o::kEventSignalBSiteAob, o::kEventSignalBSiteCall, "event_get_signal_b", &s.get_signal_b);
    call(o::kEventSignalGrowSiteAob, o::kEventSignalGrowSiteCall, "event_signal_grow",
         &s.signal_grow);
    entry(o::kCreateChildSliderAob, "ui_create_child_slider", &s.create_child_slider);
    entry(o::kAddTabAob, "TabContainer::add_tab_simple", &s.add_tab);
    entry(o::kSetCollapsedAob, "CollapsableFrame::set_collapsed", &s.set_collapsed);
    if (!ok) {
        return nullptr;
    }
    found = s;
    return &*found;
}

// ---- The tree ---------------------------------------------------------------

uintptr_t create_control(const ControlSites& s, uintptr_t manager, const std::wstring& type) {
    const GameWString t = borrow(type);
    return fn<CreateFn>(s.create_by_type_name)(nullptr, manager, &t);
}

uintptr_t control_manager(uintptr_t control) {
    return at<uintptr_t>(control, o::kUiControlManager);
}

void load_ui(const ControlSites& s, uintptr_t control, const std::wstring& path) {
    const GameWString p = borrow(path);
    fn<LoadUiFn>(s.load_ui_file)(control, &p);
}

uintptr_t find_child(const ControlSites& s, uintptr_t control, std::wstring_view path) {
    const PathView p{path.data(), path.size()};
    return fn<FindFn>(s.find_child_by_path)(control + o::kUiChildrenHolder, &p);
}

std::size_t child_count(uintptr_t control) {
    const auto begin = at<uintptr_t>(control, o::kUiChildren);
    const auto end = at<uintptr_t>(control, o::kUiChildren + 8);
    return (end - begin) / 8;
}

uintptr_t child_at(uintptr_t control, std::size_t index) {
    return at<uintptr_t*>(control, o::kUiChildren)[index];
}

uintptr_t parent(uintptr_t control) {
    return at<uintptr_t>(control, o::kUiParent);
}

void add_child(const ControlSites& s, uintptr_t parent_, uintptr_t child) {
    insert_child(s, parent_, child_count(parent_), child);
}

void insert_child(const ControlSites& s, uintptr_t parent_, std::size_t index, uintptr_t child) {
    fn<InsertFn>(s.insert_child)(parent_ + o::kUiChildrenHolder, index, child);
}

std::optional<std::size_t> child_index(uintptr_t parent_, uintptr_t child) {
    const std::size_t n = child_count(parent_);
    for (std::size_t i = 0; i < n; ++i) {
        if (child_at(parent_, i) == child) {
            return i;
        }
    }
    return std::nullopt;
}

uintptr_t take_out(const ControlSites& s, uintptr_t child) {
    const uintptr_t p = parent(child);
    if (p == 0) {
        return 0;
    }
    if (const auto i = child_index(p, child)) {
        return fn<RemoveAtFn>(s.remove_child_at)(p + o::kUiChildrenHolder, *i);
    }
    return 0;
}

void destroy(const ControlSites& s, uintptr_t control) {
    fn<DestroyFn>(s.destroy_control)(control);
}

std::string id(uintptr_t control) {
    return read_wstring(control + o::kUiName).value_or(std::string());
}

void set_id(const ControlSites& s, uintptr_t control, std::wstring_view id_) {
    fn<AssignFn>(s.wstring_assign)(&at<GameWString>(control, o::kUiName), id_.data(), id_.size());
}

void set_visible(const ControlSites& s, uintptr_t control, bool v) {
    fn<SetVisibleFn>(s.set_visible)(control, v);
}

bool visible(uintptr_t control) {
    return (at<std::uint32_t>(control, o::kUiFlags) & o::kUiFlagVisible) != 0;
}

// ---- Text and state ---------------------------------------------------------

std::string text(uintptr_t label) {
    return read_wstring(label + o::kLabelText, 4096).value_or(std::string());
}

void set_size(uintptr_t control, float width, float height) {
    vslot<SetSizeFn>(control, o::kSetSizeSlot)(control, width, height);
}

void set_text(const ControlSites& s, uintptr_t label, std::wstring_view t) {
    GameWString w = game_string(s, t);
    const uintptr_t iface = label + o::kLabelTextIface;
    vslot<SetTextFn>(iface, o::kTextIfaceSetSlot)(iface, &w);
}

uintptr_t button_label(uintptr_t button) {
    return at<uintptr_t>(button, o::kButtonLabel);
}

bool checked(uintptr_t check_box) {
    return at<std::uint8_t>(check_box, o::kCheckBoxChecked) != 0;
}

void set_checked(uintptr_t check_box, bool c, bool notify) {
    vslot<SetCheckedFn>(check_box, o::kCheckBoxSetCheckedSlot)(check_box, c, notify);
}

void add_item(const ControlSites& s, uintptr_t combo_box, std::wstring_view t) {
    const uintptr_t iface = vslot<ItemIfaceFn>(combo_box, o::kItemIfaceSlot)(combo_box);
    if (iface == 0) {
        throw std::runtime_error("add_item: not a combo box");
    }
    GameWString w = game_string(s, t);
    alignas(16) std::uint8_t data[64] = {};  // an empty std::any
    vslot<AddItemFn>(iface, o::kItemsAddSlot)(iface, &w, data, true, 0);
}

std::optional<std::size_t> selected_item(uintptr_t combo_box) {
    const uintptr_t iface = vslot<ItemIfaceFn>(combo_box, o::kItemIfaceSlot)(combo_box);
    if (iface == 0) {
        throw std::runtime_error("selected_item: not a combo box");
    }
    GameOptionalIndex out{};
    vslot<GetOptionalFn>(iface, o::kItemsSelectedSlot)(iface, &out);
    return out.has_value ? std::optional<std::size_t>(out.value) : std::nullopt;
}

uintptr_t create_slider(const ControlSites& s, uintptr_t parent_) {
    return fn<CreateSliderFn>(s.create_child_slider)(parent_ + o::kUiChildrenHolder);
}

void set_slider_range(uintptr_t slider, int min, int max) {
    const uintptr_t iface = slider + o::kSliderIface;
    vslot<SliderSetRangeFn>(iface, o::kSliderIfaceSetRangeSlot)(iface, min, max);
}

void set_slider_value(uintptr_t slider, int value, bool notify) {
    const uintptr_t iface = slider + o::kSliderIface;
    vslot<SliderSetValueFn>(iface, o::kSliderIfaceSetValueSlot)(iface, value, notify, true);
}

int slider_value(uintptr_t slider) {
    return at<std::int32_t>(slider, o::kSliderValue);
}

void set_progress(uintptr_t bar, float fraction, std::uint32_t argb) {
    at<float>(bar, o::kProgressFraction) = fraction;
    at<std::uint32_t>(bar, o::kProgressColour) = argb;
    vslot<UpdateFn>(bar, o::kProgressUpdateSlot)(bar);
}

std::size_t add_tab(const ControlSites& s, uintptr_t tabs, std::wstring_view title) {
    GameWString w = game_string(s, title);
    const uintptr_t no_icon[2] = {0, 0};
    return fn<AddTabFn>(s.add_tab)(tabs, &w, 0, 0, no_icon, false);
}

uintptr_t tab_page(uintptr_t tabs, std::size_t index) {
    const uintptr_t iface = tabs + o::kTabIface;
    return vslot<GetPageFn>(iface, o::kTabGetPageSlot)(iface, index);
}

std::optional<std::size_t> selected_tab(uintptr_t tabs) {
    const uintptr_t iface = tabs + o::kTabIface;
    GameOptionalIndex out{};
    vslot<GetOptionalFn>(iface, o::kTabGetSelectedSlot)(iface, &out);
    return out.has_value ? std::optional<std::size_t>(out.value) : std::nullopt;
}

void set_collapsed(const ControlSites& s, uintptr_t frame, bool c) {
    fn<SetCollapsedFn>(s.set_collapsed)(frame, c);
}

bool collapsed(uintptr_t frame) {
    return at<std::uint8_t>(frame, o::kCollapsed) != 0;
}

// ---- Events -----------------------------------------------------------------

bool delegates_init(std::string* why) {
    if (g_page != 0) {
        return true;
    }
    void* page = VirtualAlloc(nullptr, 2 * kPage, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (page == nullptr) {
        *why = "VirtualAlloc failed";
        return false;
    }
    g_page = reinterpret_cast<uintptr_t>(page);
    // destroy(entry, flags) -> entry: nothing to free (entries live in the
    // signal's buffer).
    put(kDestroy, {0x48, 0x89, 0xC8, 0xC3});  // mov rax, rcx; ret
    // size(entry) -> kEntrySize
    put(kSize, {0xB8, kEntrySize, 0, 0, 0, 0xC3});  // mov eax, 24; ret
    // kind(entry) -> 2, as the game's own plain entries
    put(kKind, {0xB8, 2, 0, 0, 0, 0xC3});  // mov eax, 2; ret
    // invoke(entry, arg): the dispatch, when set, as dispatch(id, arg).
    {
        const auto disp = static_cast<std::int32_t>(
            static_cast<std::int64_t>(kDispatch) - static_cast<std::int64_t>(kInvoke + 7));
        std::uint8_t d[4];
        std::memcpy(d, &disp, 4);
        put(kInvoke, {
                         0x48, 0x8B, 0x05, d[0], d[1], d[2], d[3],  // mov rax, [rip+dispatch]
                         0x48, 0x85, 0xC0,                          // test rax, rax
                         0x74, 0x06,                                // jz ret
                         0x48, 0x8B, 0x49, 0x08,                    // mov rcx, [rcx+8] (the id)
                         0xFF, 0xE0,                                // jmp rax
                         0xC3,                                      // ret
                     });
    }
    // clone(entry, out) -> out: the entry's bytes.
    put(kClone, {
                    0x0F, 0x10, 0x01,        // movups xmm0, [rcx]
                    0x0F, 0x11, 0x02,        // movups [rdx], xmm0
                    0x48, 0x8B, 0x41, 0x10,  // mov rax, [rcx+16]
                    0x48, 0x89, 0x42, 0x10,  // mov [rdx+16], rax
                    0x48, 0x89, 0xD0,        // mov rax, rdx
                    0xC3,                    // ret
                });
    put(kNothing, {0xC3});
    auto* vt = reinterpret_cast<uintptr_t*>(g_page + kVtable);
    for (const std::size_t f : {kDestroy, kSize, kKind, kInvoke, kClone, kNothing}) {
        *vt++ = g_page + f;
    }
    DWORD old = 0;
    if (!VirtualProtect(page, kPage, PAGE_EXECUTE_READ, &old)) {
        *why = "VirtualProtect failed";
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), page, kPage);
    return true;
}

void set_dispatch(Dispatch dispatch) {
    reinterpret_cast<std::atomic<uintptr_t>*>(g_page + kDispatch)
        ->store(reinterpret_cast<uintptr_t>(dispatch));
}

void connect(const ControlSites& s, Signal signal, uintptr_t event, uintptr_t id_) {
    const uintptr_t getter = signal == Signal::A ? s.get_signal_a : s.get_signal_b;
    SharedSignal sp{};
    fn<GetSignalFn>(getter)(event, &sp, true);
    const uintptr_t sig = sp.signal;
    // As the game's connect helpers: past the last entry, the buffer grown
    // when the entry and the terminator do not fit.
    uintptr_t end = at<uintptr_t>(sig, o::kSignalEntries);
    while (at<uintptr_t>(end, 0) != 0) {
        end += vslot<EntrySizeFn>(end, 1)(end);
    }
    const uintptr_t buffer = at<uintptr_t>(sig, o::kSignalEntries);
    const std::size_t capacity =
        buffer == sig + o::kSignalInline ? o::kSignalInlineBytes : at<std::size_t>(sig, o::kSignalInline);
    if (buffer + capacity - end < kEntrySize + 8) {
        fn<GrowFn>(s.signal_grow)(sig);
        end += at<uintptr_t>(sig, o::kSignalEntries) - buffer;
    }
    at<uintptr_t>(end, 0) = g_page + kVtable;
    at<uintptr_t>(end, 8) = id_;
    at<uintptr_t>(end, 16) = 0;
    at<uintptr_t>(end, kEntrySize) = 0;
    release(sp);
}

}  // namespace poe2::game::ui
