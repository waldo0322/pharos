// SPDX-License-Identifier: MIT
// Direct3D 11 device, swap chain and back-buffer read-back for the render thread (CH13 13.1.2).
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstdint>
#include <vector>

struct HWND__;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGISwapChain;
struct ID3D11RenderTargetView;

namespace sim::gui {

class D3dHost {
 public:
  D3dHost() = default;
  ~D3dHost() { destroy(); }
  D3dHost(const D3dHost&) = delete;
  D3dHost& operator=(const D3dHost&) = delete;

  bool create(HWND__* hwnd);  // hardware device, WARP if no hardware device is available
  void destroy();
  void resize(unsigned width, unsigned height);  // 0 x 0 is ignored (minimised window)
  void begin_frame(const float clear_rgba[4]);   // bind and clear the back buffer
  // Copies the back buffer (after drawing, before Present) into tightly packed top-down BGRA8.
  bool read_back(std::vector<std::uint8_t>* bgra, unsigned* width, unsigned* height);
  long present(unsigned sync_interval);          // HRESULT of IDXGISwapChain::Present

  ID3D11Device* device() const { return device_; }
  ID3D11DeviceContext* context() const { return context_; }
  bool warp() const { return warp_; }

 private:
  void create_target();
  void release_target();

  ID3D11Device* device_ = nullptr;
  ID3D11DeviceContext* context_ = nullptr;
  IDXGISwapChain* swap_chain_ = nullptr;
  ID3D11RenderTargetView* rtv_ = nullptr;
  bool warp_ = false;
};

}  // namespace sim::gui
