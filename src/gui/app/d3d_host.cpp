// SPDX-License-Identifier: MIT
#include "gui/app/d3d_host.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

namespace sim::gui {

namespace {

template <class T>
void release(T*& p) {
  if (p != nullptr) {
    p->Release();
    p = nullptr;
  }
}

}  // namespace

bool D3dHost::create(HWND__* hwnd) {
  DXGI_SWAP_CHAIN_DESC sd{};
  sd.BufferCount = 2;
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferDesc.RefreshRate.Numerator = 60;
  sd.BufferDesc.RefreshRate.Denominator = 1;
  sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = hwnd;
  sd.SampleDesc.Count = 1;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

  const D3D_FEATURE_LEVEL levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
  D3D_FEATURE_LEVEL got{};
  HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                             D3D11_SDK_VERSION, &sd, &swap_chain_, &device_, &got, &context_);
  if (hr == DXGI_ERROR_UNSUPPORTED) {
    hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
                                       &sd, &swap_chain_, &device_, &got, &context_);
    warp_ = SUCCEEDED(hr);
  }
  if (hr != S_OK) {
    destroy();
    return false;
  }
  IDXGIFactory* factory = nullptr;
  if (SUCCEEDED(swap_chain_->GetParent(__uuidof(IDXGIFactory), reinterpret_cast<void**>(&factory)))) {
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    factory->Release();
  }
  create_target();
  return rtv_ != nullptr;
}

void D3dHost::destroy() {
  release_target();
  release(swap_chain_);
  release(context_);
  release(device_);
}

void D3dHost::create_target() {
  ID3D11Texture2D* back = nullptr;
  if (FAILED(swap_chain_->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back)))) return;
  device_->CreateRenderTargetView(back, nullptr, &rtv_);
  back->Release();
}

void D3dHost::release_target() { release(rtv_); }

void D3dHost::resize(unsigned width, unsigned height) {
  if (swap_chain_ == nullptr || width == 0 || height == 0) return;
  release_target();
  swap_chain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
  create_target();
}

void D3dHost::begin_frame(const float clear_rgba[4]) {
  context_->OMSetRenderTargets(1, &rtv_, nullptr);
  context_->ClearRenderTargetView(rtv_, clear_rgba);
}

bool D3dHost::read_back(std::vector<std::uint8_t>* bgra, unsigned* width, unsigned* height) {
  ID3D11Texture2D* back = nullptr;
  if (FAILED(swap_chain_->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back)))) return false;
  D3D11_TEXTURE2D_DESC desc{};
  back->GetDesc(&desc);
  D3D11_TEXTURE2D_DESC sd = desc;
  sd.Usage = D3D11_USAGE_STAGING;
  sd.BindFlags = 0;
  sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  sd.MiscFlags = 0;
  ID3D11Texture2D* staging = nullptr;
  bool ok = SUCCEEDED(device_->CreateTexture2D(&sd, nullptr, &staging));
  if (ok) {
    context_->CopyResource(staging, back);
    D3D11_MAPPED_SUBRESOURCE map{};
    ok = SUCCEEDED(context_->Map(staging, 0, D3D11_MAP_READ, 0, &map));
    if (ok) {
      *width = desc.Width;
      *height = desc.Height;
      bgra->assign(static_cast<std::size_t>(desc.Width) * desc.Height * 4u, 0);
      for (unsigned y = 0; y < desc.Height; ++y) {
        const auto* src = static_cast<const std::uint8_t*>(map.pData) + static_cast<std::size_t>(y) * map.RowPitch;
        std::uint8_t* dst = bgra->data() + static_cast<std::size_t>(y) * desc.Width * 4u;
        for (unsigned x = 0; x < desc.Width; ++x) {  // R8G8B8A8 -> B8G8R8A8, opaque
          dst[4 * x + 0] = src[4 * x + 2];
          dst[4 * x + 1] = src[4 * x + 1];
          dst[4 * x + 2] = src[4 * x + 0];
          dst[4 * x + 3] = 0xFF;
        }
      }
      context_->Unmap(staging, 0);
    }
    staging->Release();
  }
  back->Release();
  return ok;
}

long D3dHost::present(unsigned sync_interval) { return swap_chain_->Present(sync_interval, 0); }

}  // namespace sim::gui
