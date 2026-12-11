#include "parts.hpp"

#include "base/event_log.hpp"
#include "host/overlay.hpp"

#include <d3d12.h>

#include "imgui.h"
#include "imgui_impl_dx12.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace poe2::overlay {
namespace {

constexpr UINT kFrames = 4;

ID3D12Device* g_device = nullptr;
ID3D12CommandQueue* g_queue = nullptr;
// Where the DIRECT queue is on a DXGI swapchain object, learned on the dummy:
// at g_queue_off, or at g_queue_off of the object at g_inner_sc_off.
std::size_t g_queue_off = 0;
std::size_t g_inner_sc_off = 0;
// The swapchain the queue was last looked for on.
IDXGISwapChain* g_queue_search_swap = nullptr;
ID3D12DescriptorHeap* g_rtv_heap = nullptr;
ID3D12DescriptorHeap* g_srv_heap = nullptr;
ID3D12CommandAllocator* g_alloc[kFrames]{};
ID3D12GraphicsCommandList* g_cmd[kFrames]{};
// List left open by Reset, so a fault can Close it before the next Present.
ID3D12GraphicsCommandList* g_open_cmd = nullptr;
UINT64 g_frame_fence[kFrames]{};
// ImGui DX12 cycles its own vertex buffers, independent of the backbuffer.
UINT64 g_imgui_fence[kFrames]{};
UINT g_imgui_slot = 0;
ID3D12Fence* g_fence = nullptr;
UINT64 g_fence_val = 0;
HANDLE g_fence_event = nullptr;
UINT g_rtv_stride = 0;
// The swapchain drawn on last and its buffers' size and format, to log when
// the game replaces or resizes it. No reference to it or its buffers is
// held from one frame to the next: a back buffer keeps its swapchain alive,
// and the game cannot make a new one for its window while the old one lives
// ("unable to re-create swapchain ... a third-party program").
IDXGISwapChain* g_seen_swap = nullptr;
UINT g_bb_w = 0;
UINT g_bb_h = 0;
DXGI_FORMAT g_bb_format = DXGI_FORMAT_R8G8B8A8_UNORM;
// The format ImGui's pipeline draws into (the back buffers' at init).
DXGI_FORMAT g_imgui_format = DXGI_FORMAT_UNKNOWN;
bool g_backend = false;

template <typename T>
void drop(T*& p) {
    if (p != nullptr) {
        p->Release();
        p = nullptr;
    }
}

bool ptr_readable(const void* p, std::size_t bytes) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (p == nullptr || VirtualQuery(p, &mbi, sizeof(mbi)) == 0) {
        return false;
    }
    if (mbi.State != MEM_COMMIT) {
        return false;
    }
    const DWORD prot = mbi.Protect & 0xff;
    if (prot == PAGE_NOACCESS || prot == PAGE_EXECUTE || prot == PAGE_EXECUTE_WRITECOPY) {
        return false;
    }
    const auto* start = static_cast<const std::uint8_t*>(p);
    const auto* region_end = static_cast<const std::uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
    return start + bytes <= region_end;
}

HRESULT qi_command_queue_seh(void* p, ID3D12CommandQueue** out) {
    __try {
        return static_cast<IUnknown*>(p)->QueryInterface(IID_PPV_ARGS(out));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return E_POINTER;
    }
}

// A probe: what is at the offset may not be an object at all.
HRESULT qi_command_queue(void* p, ID3D12CommandQueue** out) {
    *out = nullptr;
    crash_probe_enter();
    const HRESULT hr = qi_command_queue_seh(p, out);
    crash_probe_leave();
    return hr;
}

ID3D12CommandQueue* as_direct_queue(void* p) {
    if (!ptr_readable(p, sizeof(void*))) {
        return nullptr;
    }
    ID3D12CommandQueue* q = nullptr;
    if (FAILED(qi_command_queue(p, &q)) || q == nullptr) {
        return nullptr;
    }
    if (q->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) {
        q->Release();
        return nullptr;
    }
    return q;
}

void* read_ptr_at(void* obj, std::size_t off) {
    auto* slot = reinterpret_cast<void**>(static_cast<std::uint8_t*>(obj) + off);
    if (!ptr_readable(slot, sizeof(void*))) {
        return nullptr;
    }
    return *slot;
}

std::size_t offset_of_ptr(void* obj, const void* needle, int slots) {
    if (obj == nullptr || needle == nullptr) {
        return 0;
    }
    auto* words = reinterpret_cast<void**>(obj);
    for (int i = 1; i < slots; ++i) {
        if (!ptr_readable(words + i, sizeof(void*))) {
            break;
        }
        if (words[i] == needle) {
            return static_cast<std::size_t>(i) * sizeof(void*);
        }
    }
    return 0;
}

void learn_queue_offset(void* swap, ID3D12CommandQueue* queue) {
    constexpr int kSlots = 96;
    if (const std::size_t off = offset_of_ptr(swap, queue, kSlots)) {
        g_queue_off = off;
        g_inner_sc_off = 0;
        auto e = host_event("dx12_queue_offset");
        e.hex("offset", off);
        events().write(std::move(e));
        return;
    }
    auto* words = reinterpret_cast<void**>(swap);
    for (int i = 1; i < kSlots; ++i) {
        if (!ptr_readable(words + i, sizeof(void*))) {
            break;
        }
        const std::size_t off = offset_of_ptr(words[i], queue, kSlots);
        if (off != 0) {
            g_inner_sc_off = static_cast<std::size_t>(i) * sizeof(void*);
            g_queue_off = off;
            auto e = host_event("dx12_queue_offset");
            e.hex("offset", off).hex("inner", g_inner_sc_off);
            events().write(std::move(e));
            return;
        }
    }
    auto e = host_event("dx12_queue_offset", false);
    e.add("why", "not on the dummy swapchain");
    events().write(std::move(e));
}

ID3D12CommandQueue* queue_at_learned_offset(void* swap) {
    if (g_queue_off == 0) {
        return nullptr;
    }
    void* obj = swap;
    if (g_inner_sc_off != 0) {
        obj = read_ptr_at(swap, g_inner_sc_off);
        if (obj == nullptr) {
            return nullptr;
        }
    }
    return as_direct_queue(read_ptr_at(obj, g_queue_off));
}

void wait_fence(UINT64 value) {
    if (g_fence == nullptr || value == 0 || g_fence->GetCompletedValue() >= value) {
        return;
    }
    if (FAILED(g_fence->SetEventOnCompletion(value, g_fence_event))) {
        return;
    }
    if (WaitForSingleObject(g_fence_event, 500) == WAIT_TIMEOUT) {
        auto e = host_event("gpu_wait", false);
        e.add("why", "timed out");
        events().write(std::move(e));
    }
}

// Drain the game queue. Only for teardown / buffer resize.
void wait_gpu() {
    if (g_queue == nullptr || g_fence == nullptr) {
        return;
    }
    const UINT64 value = ++g_fence_val;
    if (FAILED(g_queue->Signal(g_fence, value))) {
        return;
    }
    wait_fence(value);
}

// The swapchain's buffers' description; a "swapchain_replaced" or
// "swapchain_resized" event when they are not the ones seen last.
bool track_swapchain(IDXGISwapChain* swap, IDXGISwapChain3* sc3, DXGI_SWAP_CHAIN_DESC1* d1) {
    if (FAILED(sc3->GetDesc1(d1))) {
        return false;
    }
    if (g_seen_swap == swap && g_bb_w == d1->Width && g_bb_h == d1->Height &&
        g_bb_format == d1->Format) {
        return true;
    }
    if (g_seen_swap != nullptr && g_seen_swap != swap) {
        auto e = host_event("swapchain_replaced");
        e.hex("was", reinterpret_cast<std::uintptr_t>(g_seen_swap));
        e.hex("now", reinterpret_cast<std::uintptr_t>(swap));
        e.add("w", d1->Width).add("h", d1->Height).add("format", static_cast<int>(d1->Format));
        events().write(std::move(e));
    } else if (g_seen_swap != nullptr) {
        auto e = host_event("swapchain_resized");
        e.add("was_w", g_bb_w).add("was_h", g_bb_h).add("was_format", static_cast<int>(g_bb_format));
        e.add("w", d1->Width).add("h", d1->Height).add("format", static_cast<int>(d1->Format));
        events().write(std::move(e));
    }
    g_seen_swap = swap;
    g_bb_w = d1->Width;
    g_bb_h = d1->Height;
    g_bb_format = d1->Format;
    return true;
}

// A swapchain the game made anew presents on the queue ImGui draws on. If
// not (the game made a new queue or device too), the overlay fails: drawing
// on the old queue would be wrong, and it is set up only once.
bool same_queue(IDXGISwapChain* swap) {
    static bool failed = false;
    if (failed) {
        return false;
    }
    ID3D12CommandQueue* q = queue_at_learned_offset(swap);
    const bool same = q == g_queue;
    if (q != nullptr) {
        q->Release();
    }
    if (!same) {
        failed = true;
        auto e = host_event("dx12_queue_changed", false);
        e.hex("swapchain", reinterpret_cast<std::uintptr_t>(swap));
        events().write(std::move(e));
        report(Status::Failed,
               "D3D12: the game's new swapchain presents on another queue: reload the overlay");
    }
    return same;
}

void srv_alloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* cpu,
               D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
    *cpu = g_srv_heap->GetCPUDescriptorHandleForHeapStart();
    *gpu = g_srv_heap->GetGPUDescriptorHandleForHeapStart();
}

void srv_free(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_GPU_DESCRIPTOR_HANDLE) {}

// Everything dx12_init made but the device's objects ImGui holds; with
// `queue`, the queue too.
void release(bool queue) {
    dx12_drop_buffers();
    for (auto& alloc : g_alloc) {
        drop(alloc);
    }
    for (auto& cmd : g_cmd) {
        drop(cmd);
    }
    g_open_cmd = nullptr;
    drop(g_fence);
    drop(g_rtv_heap);
    drop(g_srv_heap);
    drop(g_device);
    if (g_fence_event != nullptr) {
        CloseHandle(g_fence_event);
        g_fence_event = nullptr;
    }
    if (queue) {
        drop(g_queue);
        g_queue_search_swap = nullptr;
    }
}

}  // namespace

bool hook_d3d12_dummy(HWND dummy) {
    ID3D12Device* device = nullptr;
    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
        auto e = host_event("d3d12_dummy", false);
        e.add("why", "D3D12CreateDevice");
        events().write(std::move(e));
        return false;
    }
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12CommandQueue* queue = nullptr;
    if (FAILED(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)))) {
        auto e = host_event("d3d12_dummy", false);
        e.add("why", "command queue");
        events().write(std::move(e));
        device->Release();
        return false;
    }
    IDXGIFactory4* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        auto e = host_event("d3d12_dummy", false);
        e.add("why", "DXGI factory");
        events().write(std::move(e));
        queue->Release();
        device->Release();
        return false;
    }
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.BufferCount = 2;
    sd.Width = 2;
    sd.Height = 2;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.SampleDesc.Count = 1;
    IDXGISwapChain1* sc1 = nullptr;
    if (FAILED(factory->CreateSwapChainForHwnd(queue, dummy, &sd, nullptr, nullptr, &sc1))) {
        auto e = host_event("d3d12_dummy", false);
        e.add("why", "CreateSwapChainForHwnd");
        events().write(std::move(e));
        factory->Release();
        queue->Release();
        device->Release();
        return false;
    }
    IDXGISwapChain4* sc4 = nullptr;
    sc1->QueryInterface(IID_PPV_ARGS(&sc4));
    IDXGISwapChain* hooked = sc4 != nullptr ? static_cast<IDXGISwapChain*>(sc4) : sc1;
    hook_present_on_swap(hooked, sc1, "d3d12");
    learn_queue_offset(hooked, queue);
    if (sc4 != nullptr) {
        sc4->Release();
    }
    sc1->Release();
    factory->Release();
    queue->Release();
    device->Release();
    return true;
}

bool dx12_queue(IDXGISwapChain* swap) {
    if (g_queue != nullptr) {
        return true;
    }
    if (g_queue_search_swap == swap) {
        return false;  // looked for on this one already
    }
    g_queue_search_swap = swap;
    g_queue = queue_at_learned_offset(swap);
    if (g_queue != nullptr) {
        return true;
    }
    char note[160];
    std::snprintf(note, sizeof(note),
                  "D3D12: no DIRECT command queue at the dummy's offset 0x%zx (inner 0x%zx) of "
                  "swapchain %p: nothing can be drawn",
                  g_queue_off, g_inner_sc_off, static_cast<void*>(swap));
    auto e = host_event("dx12_queue", false);
    e.add("why", "no DIRECT command queue at the dummy's offset").hex("offset", g_queue_off);
    e.hex("inner", g_inner_sc_off).hex("swapchain", reinterpret_cast<std::uintptr_t>(swap));
    events().write(std::move(e));
    report(Status::Failed, note);
    return false;
}

bool dx12_init(IDXGISwapChain* swap) {
    if (g_queue == nullptr) {
        return false;
    }
    ID3D12Device* device = nullptr;
    if (FAILED(swap->GetDevice(IID_PPV_ARGS(&device))) || device == nullptr) {
        auto e = host_event("dx12_init", false);
        e.add("why", "GetDevice");
        events().write(std::move(e));
        return false;
    }
    g_device = device;
    IDXGISwapChain3* sc3 = nullptr;
    if (FAILED(swap->QueryInterface(IID_PPV_ARGS(&sc3))) || sc3 == nullptr) {
        auto e = host_event("dx12_init", false);
        e.add("why", "QueryInterface IDXGISwapChain3");
        events().write(std::move(e));
        release(false);
        return false;
    }
    const auto fail = [&](const char* what) {
        auto e = host_event("dx12_init", false);
        e.add("why", what);
        events().write(std::move(e));
        sc3->Release();
        release(false);
        return false;
    };
    g_rtv_stride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_DESCRIPTOR_HEAP_DESC rtv_desc{};
    rtv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtv_desc.NumDescriptors = kFrames;
    if (FAILED(device->CreateDescriptorHeap(&rtv_desc, IID_PPV_ARGS(&g_rtv_heap)))) {
        return fail("the RTV heap");
    }
    D3D12_DESCRIPTOR_HEAP_DESC srv_desc{};
    srv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srv_desc.NumDescriptors = 1;
    srv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device->CreateDescriptorHeap(&srv_desc, IID_PPV_ARGS(&g_srv_heap)))) {
        return fail("the SRV heap");
    }
    for (UINT i = 0; i < kFrames; ++i) {
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                  IID_PPV_ARGS(&g_alloc[i])))) {
            return fail("a command allocator");
        }
        if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_alloc[i],
                                             nullptr, IID_PPV_ARGS(&g_cmd[i])))) {
            return fail("a command list");
        }
        g_cmd[i]->Close();
    }
    if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) {
        return fail("the fence");
    }
    g_fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (g_fence_event == nullptr) {
        return fail("the fence event");
    }
    DXGI_SWAP_CHAIN_DESC1 d1{};
    if (!track_swapchain(swap, sc3, &d1)) {
        return fail("the swapchain's description");
    }

    ImGui_ImplDX12_InitInfo info{};
    info.Device = device;
    info.CommandQueue = g_queue;
    info.NumFramesInFlight = static_cast<int>(kFrames);
    info.RTVFormat = g_bb_format;
    g_imgui_format = g_bb_format;
    info.SrvDescriptorHeap = g_srv_heap;
    info.SrvDescriptorAllocFn = &srv_alloc;
    info.SrvDescriptorFreeFn = &srv_free;
    if (!ImGui_ImplDX12_Init(&info)) {
        return fail("ImGui_ImplDX12_Init");
    }
    sc3->Release();
    g_backend = true;
    auto e = host_event("dx12_init");
    e.add("buffers", d1.BufferCount).add("format", static_cast<int>(g_bb_format));
    e.add("w", g_bb_w).add("h", g_bb_h);
    events().write(std::move(e));
    return true;
}

void dx12_render(IDXGISwapChain* swap) {
    IDXGISwapChain3* sc3 = nullptr;
    if (FAILED(swap->QueryInterface(IID_PPV_ARGS(&sc3))) || sc3 == nullptr) {
        return;
    }
    if (swap != g_seen_swap && !same_queue(swap)) {
        sc3->Release();
        return;
    }
    DXGI_SWAP_CHAIN_DESC1 d1{};
    if (!track_swapchain(swap, sc3, &d1) || d1.Format != g_imgui_format) {
        // Another format than ImGui's pipeline was made for: not drawn.
        sc3->Release();
        return;
    }
    const UINT frame = sc3->GetCurrentBackBufferIndex();
    if (frame >= kFrames) {
        sc3->Release();
        return;
    }
    // Skip this frame when the allocator or the ImGui buffer we would reuse
    // is still on the GPU. Waiting here stalls Present and drops FPS.
    const UINT imgui_slot = g_imgui_slot % kFrames;
    if (g_fence == nullptr || g_cmd[frame] == nullptr || g_alloc[frame] == nullptr) {
        sc3->Release();
        return;
    }
    const UINT64 done = g_fence->GetCompletedValue();
    if (done < g_frame_fence[frame] || done < g_imgui_fence[imgui_slot]) {
        sc3->Release();
        return;
    }
    HRESULT hr = g_alloc[frame]->Reset();
    if (FAILED(hr)) {
        auto e = host_event("dx12_draw", false);
        e.add("why", "allocator Reset").hex("hr", static_cast<std::uint32_t>(hr));
        events().write(std::move(e));
        sc3->Release();
        return;
    }
    auto* cmd = g_cmd[frame];
    hr = cmd->Reset(g_alloc[frame], nullptr);
    if (FAILED(hr)) {
        auto e = host_event("dx12_draw", false);
        e.add("why", "command list Reset").hex("hr", static_cast<std::uint32_t>(hr));
        events().write(std::move(e));
        sc3->Release();
        return;
    }
    // This frame's back buffer, held only until the list is submitted (the
    // swapchain keeps it alive while the GPU draws on it). Its RTV is read
    // when OMSetRenderTargets is recorded, so the slot is rewritten freely.
    ID3D12Resource* bb = nullptr;
    hr = sc3->GetBuffer(frame, IID_PPV_ARGS(&bb));
    if (FAILED(hr) || bb == nullptr) {
        auto e = host_event("dx12_draw", false);
        e.add("why", "GetBuffer").add("buffer", frame).hex("hr", static_cast<std::uint32_t>(hr));
        events().write(std::move(e));
        cmd->Close();
        sc3->Release();
        return;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = g_rtv_heap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += static_cast<SIZE_T>(frame) * g_rtv_stride;
    g_device->CreateRenderTargetView(bb, nullptr, rtv);
    g_open_cmd = cmd;

    D3D12_RESOURCE_BARRIER to_rt{};
    to_rt.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    to_rt.Transition.pResource = bb;
    to_rt.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    to_rt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    to_rt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmd->ResourceBarrier(1, &to_rt);
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    cmd->SetDescriptorHeaps(1, &g_srv_heap);
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), cmd);
    g_imgui_slot++;

    D3D12_RESOURCE_BARRIER to_present = to_rt;
    to_present.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    to_present.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    cmd->ResourceBarrier(1, &to_present);
    hr = cmd->Close();
    g_open_cmd = nullptr;
    if (FAILED(hr)) {
        auto e = host_event("dx12_draw", false);
        e.add("why", "command list Close").hex("hr", static_cast<std::uint32_t>(hr));
        events().write(std::move(e));
        bb->Release();
        sc3->Release();
        return;
    }
    ID3D12CommandList* lists[] = {cmd};
    g_queue->ExecuteCommandLists(1, lists);
    bb->Release();
    const UINT64 value = ++g_fence_val;
    if (SUCCEEDED(g_queue->Signal(g_fence, value))) {
        g_frame_fence[frame] = value;
        g_imgui_fence[imgui_slot] = value;
    }
    sc3->Release();
}

void dx12_after_fault() {
    if (g_open_cmd != nullptr) {
        g_open_cmd->Close();
        g_open_cmd = nullptr;
    }
}

void dx12_drop_buffers() {
    // Our draws on the old buffers done before the game resizes them.
    wait_gpu();
}

void dx12_shutdown() {
    if (g_backend) {
        ImGui_ImplDX12_Shutdown();
        g_backend = false;
    }
    release(true);
    g_queue_off = 0;
    g_inner_sc_off = 0;
}

}  // namespace poe2::overlay
