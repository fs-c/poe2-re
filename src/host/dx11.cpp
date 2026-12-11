#include "parts.hpp"

#include "base/event_log.hpp"

#include <d3d11.h>

#include "imgui.h"
#include "imgui_impl_dx11.h"

namespace poe2::overlay {
namespace {

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
bool g_backend = false;

template <typename T>
void drop(T*& p) {
    if (p != nullptr) {
        p->Release();
        p = nullptr;
    }
}

// The frame's render target view on the current back buffer, made for this
// frame only: a view keeps its back buffer, and so the swapchain, alive, and
// the game cannot make a new swapchain for its window while the old one
// lives. Null when it cannot be made.
ID3D11RenderTargetView* frame_rtv(IDXGISwapChain* swap) {
    ID3D11Texture2D* bb = nullptr;
    if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&bb))) || bb == nullptr) {
        return nullptr;
    }
    ID3D11RenderTargetView* rtv = nullptr;
    if (FAILED(g_device->CreateRenderTargetView(bb, nullptr, &rtv))) {
        rtv = nullptr;
    }
    bb->Release();
    return rtv;
}

}  // namespace

bool hook_d3d11_dummy(HWND dummy) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = dummy;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swap = nullptr;
    D3D_FEATURE_LEVEL level{};
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                             levels, 1, D3D11_SDK_VERSION, &sd, &swap,
                                             &device, &level, &context))) {
        auto e = host_event("d3d11_dummy", false);
        e.add("why", "swapchain");
        events().write(std::move(e));
        return false;
    }
    IDXGISwapChain1* sc1 = nullptr;
    if (SUCCEEDED(swap->QueryInterface(IID_PPV_ARGS(&sc1))) && sc1 != nullptr) {
        hook_present_on_swap(swap, sc1, "d3d11");
        sc1->Release();
    }
    context->Release();
    device->Release();
    swap->Release();
    return true;
}

bool dx11_init(IDXGISwapChain* swap) {
    ID3D11Device* device = nullptr;
    if (FAILED(swap->GetDevice(IID_PPV_ARGS(&device))) || device == nullptr) {
        auto e = host_event("dx11_init", false);
        e.add("why", "GetDevice");
        events().write(std::move(e));
        return false;
    }
    ID3D11DeviceContext* context = nullptr;
    device->GetImmediateContext(&context);
    if (context == nullptr) {
        auto e = host_event("dx11_init", false);
        e.add("why", "no immediate context");
        events().write(std::move(e));
        device->Release();
        return false;
    }
    g_device = device;
    g_ctx = context;
    if (!ImGui_ImplDX11_Init(device, context)) {
        auto e = host_event("dx11_init", false);
        e.add("why", "ImGui_ImplDX11_Init");
        events().write(std::move(e));
        dx11_shutdown();
        return false;
    }
    g_backend = true;
    events().write(host_event("dx11_init"));
    return true;
}

void dx11_render(IDXGISwapChain* swap) {
    ID3D11RenderTargetView* rtv = frame_rtv(swap);
    if (rtv == nullptr) {
        return;
    }
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    // Unbound: the context would keep a reference to it.
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    rtv->Release();
}

void dx11_drop_buffers() {
    // Nothing of the back buffers is held between frames (frame_rtv).
}

void dx11_shutdown() {
    if (g_backend) {
        ImGui_ImplDX11_Shutdown();
        g_backend = false;
    }
    dx11_drop_buffers();
    drop(g_ctx);
    drop(g_device);
}

}  // namespace poe2::overlay
